import { Matrix4, Vector3 } from 'three'
import { signs } from '../geometry.js'
import { Writer, TAU, mix, limit, smooth, rnd, path } from '../skin.js'
import { bucket as b, tray as m, innerRadius } from './excavation-plans.js'
import { marked } from './excavation-parts.js'

const outer=y=>innerRadius(y)+.0038
const polar=(r,y,a)=>[r*Math.cos(a),y,-r*Math.sin(a)]
const graphite=[0x34383a,0x353b3c,0x3e4444,0x303436]

function digBucket(w){
  const seed=w.seed,base=graphite[Math.floor(rnd(seed,33)*graphite.length)]
  const n=w.detail(112,60,32),sides=w.detail(14,10,6)
  // Meridian runs from the underside, over the rolled lip and back inside.
  // Abrasion bands and soil collect in the same grooves as the moulded seams.
  const shell=(id,profile,color=base,inside=false)=>{
    w.skin(id,'resin',color,n,profile.length-1,(u,v,i,j)=>{
      const [r,y,tone=1]=profile[j],a=TAU*u
      const smear=(.5+.25*Math.sin(a*7+seed+y*15)+.25*Math.cos(a*17-y*32))*smooth(.12,.015,y)
      const shade=tone*(1+.10*smear+.03*Math.sin(5*a+37*y))*(inside?.72+.28*smooth(.018,.285,y):1)
      const uv=r<.109&&y<.014?[r*Math.cos(a)/.24,r*Math.sin(a)/.24]:[u*3,y/.28]
      return [...polar(r,y,a),...uv,shade,.38*smear]
    },{seam:true,centre:profile[0][0]===0})
  }
  shell('base.recess',[[0,.008,.85],[.025,.008,.80],[.09,.008,.84],[.103,.008,.60],[.106,.007,.65],
    [.107,.003,.98],[.108,.0008,.91],[.109,0,1.21],[b.foot,0,1.26],[.112,.001,1.13],[.112,.005,.95]])
  shell('body.lower',[[.112,.005,.95],[.1125,.008,1.17],[.113,.011,1.05],[.113,.014,.8],
    [outer(.018),.018,.88],[outer(.022),.022,.98],
    ...path(w.detail(22,10,4),t=>{const y=mix(.026,.238,t);return [outer(y),y,.96+.04*t]})])
  shell('body.band',[[outer(.238),.238,1],[outer(.242),.242,.72],[.147,.243,.67],[.1475,.244,1.18],
    [.1478,.247,1.27],[.147,.248,.91],[outer(.249),.249,.86],[outer(.258),.258,.91],
    [outer(.269),.269,.68],[.151,.270,.64],[.152,.271,1.11],[.152,.273,1.06],[.151,.274,.83],
    [.1485,.2745,.74],[.149,.277,.66]])
  shell('rim.turn',[[.149,.277,.66],[.152,.276,.78],[.154,.274,.94],[.155,.273,1.29],
    [.157,.273,1.14],[.158,.274,.94],[.158,.283,1.11],[.1575,.286,1.28],[.156,.288,1.42],
    [.154,.289,1.38],[.149,.289,1.4],[.146,.288,1.15],[.145,.286,.92],[b.mouth,.28,.84]])
  const lining=path(w.detail(22,10,5),t=>{const y=mix(.28,.019,t);return [innerRadius(y),y,1-.23*t]})
  shell('body.lining',[...lining,[.108,.016,.64],[.106,.014,.6],[.103,b.floor,.65]],base,true)
  w.skin('base.inner','resin',base,n,3,(u,v)=>[...polar(.103*v,b.floor,u*TAU),v*Math.cos(TAU*u)*.42,v*Math.sin(TAU*u)*.42,.84-.36*v,.11],{seam:true,centre:true,reverse:true})
  const rod=(id,slot,c,p,q,r,opts={})=>w.sweep(id,slot,c,[p,q],r,{n:sides,...opts})
  for(const s of [-1,1]){
    const x=t=>t*s
    // Pressed bosses surround the swivel pin. The three fins tie each ear to the rim.
    const rib=(z,k)=>{
      const rows=[[.224,.139,.142],[.237,.140,.153],[.263,.144,.154],[.279,.146,.155]]
      const at=(i,j)=>{
        const [y,lo,hi]=rows[j],t=i%4
        const a=t===1||t===2?hi:lo
        return [x(a),y,z+(t<2?.0015:-.0015),y/.28,a/.28,t===1||t===2?1.09:.70]
      }
      for(let i=0;i<4;i++)w.skin('ear.'+s+'.fin.'+k+'.'+i,'resin',base,1,3,
        (u,v,ii,j)=>at(i+ii,j),{reverse:s<0})
    }
    for(const z of [-.016,0,.016])rib(z,Math.sign(z))
    rod('ear.'+s+'.boss','resin',base,[x(.141),b.pivot,0],[x(.1555),b.pivot,0],.0145,{n:w.detail(32,20,12)})
    rod('ear.'+s+'.bezel','resin',0x44484a,[x(.155),b.pivot,0],[x(.1575),b.pivot,0],.011)
    rod('ear.'+s+'.pin','steel',0x85857e,[x(.1557),b.pivot,0],[x(.1654),b.pivot,0],.0042)
    rod('ear.'+s+'.rivet','steel',0xb7b5ac,[x(.1644),b.pivot,0],[x(.166),b.pivot,0],.006)
    if(w.lod!=='far'){
      w.sweep('seam.'+s,'resin',0x484742,path(8,t=>{
        const y=mix(.019,.227,t);return [x(outer(y)-.00012),y,0]
      }),.00043,{n:5})
    }
  }
  if(w.lod!=='far'){
    const marks=w.detail(79,24,0)
    for(let i=0;i<marks;i++){
      const d=k=>rnd(seed,800+i*11+k),a=d(0)*TAU
      const y0=i%4?.022+Math.pow(d(1),2)*.185:.28+.003*(d(1)-.5)
      const dy=y0>.26?.0015:(d(2)-.35)*.038,da=.028+.27*d(3)
      const inside=i%9===1&&y0<.23
      const row=path(6,t=>{
        const y=y0+dy*t+.00047*Math.sin(7*t+i)
        const r=y0>.26?.158:inside?innerRadius(y):outer(y)
        return polar(r+(inside?-.00004:.00005),y,a+da*t)
      })
      const dirt=i%5!==4
      w.sweep('wear.'+i,dirt?'soil':'resin',dirt?[0x715741,0x967555,0x5d4938,0x896e53][i%4]:0x67696a,
        row,t=>.000033+(.00012+.00038*d(4))*Math.sin(Math.PI*t)**.68,{n:4})
    }
    // Dried loam on the lower moulding and a few thin streaks from a wet load.
    // Patch coordinates follow the wall taper, including the back of the pail.
    for(let i=0;i<w.detail(40,13,0);i++){
      const d=k=>rnd(seed,2450+13*i+k)
      const a=TAU*d(1),y=.024+.046*d(2)**2
      const w0=.016+.058*d(3),h=.0021+.0041*d(4),drip=i%8===0
      const center=drip?.173+.021*d(6):y
      w.skin('silt.'+i,'soil',[0x81634b,0x684d36,0x564738,0x775f4d][i%4],w.detail(19,11,0),3,(u,v)=>{
        const t=u*TAU,f=v*(.75+.21*Math.sin(5*t+i)+.18*Math.cos(8*t+i*3))
        const dy=Math.sin(t)*f,dx=Math.cos(t)*f
        const yy=center+(drip?.052:h)*dy
        const angle=a+(drip?.012:w0)*dx+dy*(drip?.022:.014)
        const r=outer(yy)+.000096+.00045*(1-v)
        const q=polar(r,yy,angle)
        return [...q,angle*.95,yy/.1,(.69+.19*d(7))*(1-.4*v**3)]
      },{seam:true,centre:true,reverse:true})
    }
    for(let i=0;i<w.detail(106,25,0);i++){
      const d=k=>rnd(seed,i*9+4300+k),a=TAU*d(1),y=.019+.10*d(2)**3
      const w0=.002+.026*d(3),h=.00033+.0013*d(4)
      w.skin('soil.speck.'+i,'soil',i%3?0x765737:0xa27b54,6,2,(u,v)=>{
        const p=TAU*u,r=(.78+.22*Math.cos(p*3+i))*v
        const yy=y+h*Math.sin(p)*r
        return [...polar(outer(yy)+.00013+.00030*(1-v),yy,a+w0*r*Math.cos(p)),u,v,.89]
      },{seam:true,centre:true,reverse:true})
    }
  }
  w.rig='bail'
  const steel=0xc9c9bf
  // The straight section must pass the full overhang before it can curve inward.
  const pathHalf=[[b.pivotX,.00675,0],...path(w.detail(22,14,9),t=>{
    const a=Math.PI*.5*t
    return [.040+(b.pivotX-.040)*Math.cos(a),.049+(b.rise-.049)*Math.sin(a),0]
  })]
  const bow=[...pathHalf.map(([x,y,z])=>[-x,y,z]),[0,b.rise,0],...pathHalf.slice().reverse()]
  w.sweep('bail.wire','steel',steel,bow,b.wire,{n:sides,normal:[0,0,1],light:(t,u)=>.88+.12*Math.sin(Math.PI*t)})
  for(const s of [-1,1]){
    const eye=path(w.detail(24,16,10),t=>{
      const a=TAU*(.925*t)
      return [b.pivotX*s,.00675*Math.cos(a),s*.00675*Math.sin(a)]
    })
    w.sweep('bail.eye.'+s,'steel',0xaaa99f,eye,b.wire,{n:sides,normal:[1,0,0]})
  }
  w.rig='fixed'
}

const side=(s,z)=>(u,v,t)=>[s*u,m.height/2+v,s*(z+t)]
const end=(s,x)=>(u,v,t)=>[s*(x+t),m.height/2+v,-s*u]
const floor=z=>(u,v,t)=>[u,m.floor/2+t,z-v]

// The rounded aperture and the board share a contour parameter. The exposed
// tunnel, the worn round-over at each mouth and both faces meet edge for edge.
function board(w,id,frame,W,H,D,color,hole,index){
  const n=w.detail(8,5,3),steps=w.detail(6,3,2)
  const rx=W/2,ry=H/2,rz=D/2
  const offset=rnd(w.seed,index*5+5),height=rnd(w.seed,index*5+6)
  function contour(x,y,r,dy=0){
    const pts=[]
    for(let k=0;k<4;k++){
      const ux=k===0||k===1?1:-1,vy=k<1||k===3?-1:1
      for(let j=0;j<=n;j++){
        const a=(k-1+j/n)*TAU/4
        pts.push([ux*(x-r)+r*Math.cos(a),dy+vy*(y-r)+r*Math.sin(a)])
      }
      const [x0,y0]=pts.at(-1)
      for(let j=1;j<steps;j++)pts.push(k%2===0?[x0,mix(y0,2*dy-y0,j/steps)]:[mix(x0,-x0,j/steps),y0])
    }
    pts.push(pts[0])
    return pts
  }
  const b=.00077,c=.00123,R=.00215
  const boundary=t=>contour(rx-t,ry-t,R-t)
  const handle=t=>contour(m.holeWidth/2+t,m.holeHeight/2+t,.0126+t,m.holeY-m.height/2)
  const outer=boundary(b),inner=hole?handle(c):null,count=outer.length-1
  const vert=(x,y,t,factor=1,wall=0)=>{
    const [X,Y,Z]=frame(x,y,t)
    const dirt=smooth(.031,0,Y)*(.78+.18*Math.cos(23*X+55*Z+index))
    const hand=hole?smooth(.09,.039,Math.abs(x))*smooth(.047,.014,Math.abs(Y-m.holeY)):0
    const edge=smooth(ry-.012,ry,Math.abs(y))
    const discolour=(.97-.40*dirt-.13*hand-.036*edge)*(1+.041*Math.sin(index+16*x+11*y))
    return [X,Y,Z,x/.28+offset,(y+wall)/.28+height,discolour*factor,.04*dirt]
  }
  for(const s of signs){
    w.skin(id+'.face.'+s,'wood',color,count,w.detail(10,6,3),(u,v,i)=>{
      const [a,d]=inner?inner[i]:[0,0]
      const x=mix(a,outer[i][0],v),y=mix(d,outer[i][1],v)
      const floorDark=id.startsWith('bed')&&s>0?1-.19*v**5:1
      return vert(x,y,s*rz,(s>0?1:.92)*(1+.04*v**7)*floorDark)
    },{seam:true,reverse:s>0,centre:!inner})
  }
  for(const isHole of hole?[false,true]:[false]){
    const f=isHole?handle:boundary,e=isHole?c:b
    const bands=[[-rz,e],[-rz+.32*e,.28*e],[-rz+e,0],[rz-e,0],[rz-.32*e,.28*e],[rz,e]]
    const edges=bands.map(([,a])=>f(a))
    const part=isHole?'.handhold':'.edge'
    // Keep a separate smoothing group on the broad face and wall.
    w.skin(id+part,'wood',color,count,bands.length-1,(u,v,i,j)=>{
      const [x,y]=edges[j][i],t=bands[j][0]
      const cut=smooth(rx-.004,rx,Math.abs(x))
      const face=1+.09*Math.sin(Math.PI*v*3)
      return vert(x,y,t,face*(1-.18*cut)*(isHole?.87+.22*Math.abs(2*v-1):1),t)
    },{seam:true,reverse:isHole})
  }
}
function fastener(w,id,frame,u,v,d,k){
  const r=.00245+.00034*rnd(w.seed,k),n=w.detail(14,10,6)
  const ring=[[0,.00027],[.63*r,.00023],[.88*r,.00015],[r,-.00015]]
  w.skin(id,'steel',k%3?0x9a8d7b:0x757570,n,3,(a,t,i,j)=>{
    const [rad,lift]=ring[j],x=rad*Math.cos(TAU*a),y=rad*Math.sin(TAU*a)
    return [...frame(u+x,v+y,d+lift),x*44,y*44,1-.34*t]
  },{seam:true,centre:true,reverse:true})
  if(w.lod==='near'){
    w.skin(id+'.bruise','wood',0x885a37,n,1,(a,t)=>{
      const rad=r*(.84+.5*t+.1*Math.sin(TAU*a*4+k))
      return [...frame(u+rad*Math.cos(TAU*a),v+rad*Math.sin(TAU*a),d+.000036),a,t,t?.96:.44]
    },{seam:true,reverse:true})
  }
}
function findsTray(w){
  const length=m.length-2*m.end,width=m.depth-2*m.side,h=m.height/2
  for(const s of signs){
    const A=end(s,(m.length-m.end)/2),B=side(s,(m.depth-m.side)/2)
    board(w,'end.'+s,A,m.depth,m.height,m.end,s>0?0xd4b08a:0xd9b78c,true,3+s)
    board(w,'side.'+s,B,length,m.height,m.side,s>0?0xdcb98a:0xe2bc90,false,6+s)
    for(const z of signs)for(const y of [-.038,.001,.039])
      fastener(w,'end.'+s+'.nail.'+z+'.'+y,A,z*(m.depth-m.side)/2,y,m.end/2,Math.round(92+51*z+32*s+100*y))
    for(const f of [-1,0,1])fastener(w,'side.'+s+'.brad.'+f,B,.146*f,m.floor/2-h,m.side/2,25+f)
    if(w.lod!=='far')for(let k=0;k<w.detail(16,6,0);k++){
      const rand=i=>rnd(w.seed,31*k+7*s+i),u=(rand(1)-.5)*.291,v=.008+rand(2)*.091
      const len=.004+.033*rand(4),p=path(5,t=>B(u+len*t,v-h+.00049*Math.sin(5*t+k),m.side/2+.000023))
      w.sweep('side.'+s+'.nick.'+k,'wood',k%3?0xa4764b:0xf9dfb1,p,t=>.00002+Math.sin(Math.PI*t)*(.000075+rand(3)*.00014),{n:4})
    }
  }
  for(let i=0;i<3;i++)board(w,'bed.'+i,floor((i-1)*width/3),length,width/3,m.floor,[0xcfac82,0xdbb484,0xd7b68a][i],false,10+i)
}

function bead(w,id,slot,color,center,radii){
  const nu=w.detail(12,9,7),nv=w.detail(8,6,4)
  w.skin(id,slot,color,nu,nv,(u,v)=>{
    const a=TAU*u,b=Math.PI*v,s=Math.sin(b)
    return [center[0]+radii[0]*s*Math.cos(a),
      center[1]+radii[1]*Math.cos(b),
      center[2]+radii[2]*s*Math.sin(a),u,v,.94,.01]
  },{seam:true,poles:true})
}

function trowelBlade(w){
  const heel=.001,tip=.135
  const across=w.detail(18,14,10),length=w.detail(30,22,14)
  const width=t=>.032*Math.pow(1-t,.91)+.00013
  const centerY=t=>.00005+.00365*(1-t)
  const forgedZ=t=>.00018*Math.sin(t*TAU*1.12+w.seed*.0003)*t*(1-t)
  const thickness=(t,s)=>{
    const edge=smooth(.79,1,Math.abs(s))
    return mix(.00182*(1-.39*t),.00036*(1-.15*t),edge)
  }
  const top=(t,s)=>centerY(t)+.00112*(1-s*s*(1-t))+
    .00012*Math.sin(t*8.6+w.seed*.001)*Math.sin(Math.PI*t)
  const point=(t,s,upper)=>{
    const z=forgedZ(t)+s*width(t)
    const y=top(t,s)-(upper?0:thickness(t,s))
    const edge=smooth(.82,1,Math.abs(s))
    const light=.87+.075*Math.sin(t*11+Math.abs(s)*5)+.07*edge
    const warm=.008+.018*edge
    return [mix(heel,tip,t),y,z,mix(heel,tip,t)/.28,z/.28,light,warm]
  }
  // Crowned upper face and thin underside; the outer 20% tapers into a real edge bevel.
  w.skin('trowel.blade.face','steel',0x777b76,across,length,
    (u,v)=>point(v,u*2-1,true),{seam:false})
  w.skin('trowel.blade.underside','steel',0x666a66,across,length,
    (u,v)=>point(v,u*2-1,false),{reverse:true})
  // Narrow perimeter walls close the forged sheet and keep the tip finite.
  for(const sign of [-1,1]){
    w.skin('trowel.blade.edge.'+(sign<0?'left':'right'),'steel',0x737771,
      length,2,(u,v)=>{
        const t=u,s=sign,y0=top(t,s)-thickness(t,s),y1=top(t,s)
        const y=mix(y0,y1,v),z=forgedZ(t)+s*width(t)
        return [mix(heel,tip,t),y,z,mix(heel,tip,t)/.28,y/.28,.91+.08*v,.01]
      },{reverse:sign<0})
  }
  for(const [x,reverse,id] of [[heel,false,'trowel.blade.heel'],[tip,true,'trowel.blade.point']]){
    w.skin(id,'steel',0x70746f,across,2,(u,v)=>{
      const s=u*2-1,t=x===heel?0:1
      return [x,mix(top(t,s)-thickness(t,s),top(t,s),v),forgedZ(t)+s*width(t),
        x/.28,(forgedZ(t)+s*width(t))/.28,.90+.06*v,.01]
    },{reverse})
  }
}

function trowel(w){
  w.rig='fixed'
  trowelBlade(w)

  // A single forged tongue beds into the top of the blade, thins at its
  // leading edge and bends back into the open end of the metal collar.
  const tang=[
    [.043,.0040,0],[.033,.00455,0],[.017,.00510,0],[.001,.0057,0],
    [-.006,.0072,0],[-.011,.0105,0],[-.014,.016,0],[-.0148,.024,0],
    [-.012,.045,0],[-.012,.056,0],[-.013,.064,0],[-.015,.068,0],
    [-.019,.070,0],[-.024,.0702,0],[-.035,.067,0]
  ]
  const gauges=[[.0011,.00038],[.0036,.00085],[.005,.00122],[.0056,.0019],[.0059,.0028],
    [.006,.0033],[.006,.0034],[.0054,.0036],[.0049,.0038],[.0047,.0041],
    [.0048,.0042],[.0048,.0044],[.0049,.0046],[.005,.0046],[.0051,.0049]]
  w.sweep('trowel.cranked-tang','steel',0x68665f,tang,(_,i)=>gauges[i],
    {n:w.detail(16,10,6),normal:[0,0,1],grain:.14,light:(t,u)=>.90+.08*Math.sin(u*TAU*3+t*4)})

  // A round pommel bears on the ground. Include the two exact extreme
  // latitudes at every LOD so the support and silhouette stay put.
  const r=.0158,L=Math.hypot(.0392,.0322),dx=.0392/L,dy=.0322/L
  const head=[-1.535,-1.34,-1.13,-Math.asin(dx),-Math.asin(dy),-.44,-.22,0]
  const handle=head.map(a=>[-.1192+r*Math.sin(a)*dx,.0158+r*Math.sin(a)*dy,0])
  handle.push([-.112,.021714,0],[-.102,.030,0],[-.092,.0385,0],[-.080,.048,0],
    [-.066,.057,0],[-.054,.0625,0],[-.046,.0646,0],[-.044,.0651,0],
    [-.0426,.0655,0],[-.0416,.0658,0],[-.041,.066,0],[-.036,.0674,0])
  const radii=[...head.map(a=>r*Math.cos(a)),.01565,.0159,.0166,.0169,.0152,.0131,.01245,.01273,
    .01235,.0119,.0107,.0107]
  w.sweep('trowel.turned-wood-grip','wood',0x844724,handle,(_,i)=>radii[i],{
    n:w.detail(24,16,10),normal:[0,1,0],grain:.21,
    light:(t,u)=>.90+.16*Math.sin(u*TAU*3+1.1)+.09*Math.sin(t*TAU*4+w.seed*.001)
  })
  const ferrule=[[-.0421,.0657],[-.0416,.06585],[-.040,.06635],[-.0396,.06647],
    [-.0389,.06668],[-.031,.06905],[-.030,.06935],[-.0293,.06956]]
  const rim=[.01183,.01237,.01236,.01193,.01206,.01203,.01182,.01095]
  w.sweep('trowel.ferrule','steel',0x928775,ferrule.map(([x,y])=>[x,y,0]),(_,j)=>rim[j],
    {n:w.detail(24,14,10),normal:[0,0,1],grain:.14})
  for(const s of [-1,1])bead(w,'trowel.handle.pin.'+s,'steel',0xa8967d,
    [-.055,.0618,s*.01318],[.00215,.00215,.00083])
  if(w.lod!=='far')for(let i=0;i<w.detail(34,12,0);i++){
    const t=.14+.74*rnd(w.seed,61+i),z=(i%2?1:-1)*(.87+.09*rnd(w.seed,88+i))
    const row=[]
    for(let j=0;j<=4;j++){
      const u=t-j*.012,v=z*(1-.016*j)
      row.push([.001+.134*u,.00005+.00365*(1-u)+.00112*(1-v*v*(1-u))+
        .00012*Math.sin(u*8.6+w.seed*.001)*Math.sin(Math.PI*u)+.000064,
        v*(.032*Math.pow(1-u,.91)+.00013)+.00018*Math.sin(u*TAU*1.12+w.seed*.0003)*u*(1-u)])
    }
    // A scratch is a surface mark. It has no hidden wall under the blade.
    w.skin('trowel.hone.'+i,'steel',i%3?0xb7b6ac:0x544d40,1,row.length-1,(u,v,_,j)=>{
      const [x,y,z]=row[j],a=row[Math.max(0,j-1)],c=row[Math.min(j+1,row.length-1)]
      const dx=c[0]-a[0],dz=c[2]-a[2],d=(2*u-1)*.000058/Math.hypot(dx,dz)
      return [x-d*dz,y,z+d*dx,u,v]
    })
  }
  return w
}

function brushHairs(w){
  const bundles=w.detail(56,24,12),rows=4,columns=Math.ceil(bundles/rows)
  const hairsPer=w.detail(2,2,1),stray=w.detail(8,6,4)
  const sides=w.detail(6,5,4)
  let index=0
  const hair=(rootX,rootY,rootZ,endX,endY,endZ,key,loose=false)=>{
    const lengthJitter=(rnd(w.seed,710+key)-.5)*.0032
    const rEnd=.00013+rnd(w.seed,830+key)*.00007
    const end=[endX+lengthJitter,Math.max(endY,rEnd),endZ]
    const midX=mix(rootX,end[0],.37),midZ=mix(rootZ,end[2],.37)
    const tipX=mix(rootX,end[0],.76),tipZ=mix(rootZ,end[2],.76)
    const points=[
      [rootX,rootY,rootZ],
      [midX,mix(rootY,end[1],.32)+.00045,midZ],
      [tipX,mix(rootY,end[1],.73)+.00015,tipZ],
      end
    ]
    const base=loose?0xb39a6c:[0xc0a575,0xb39767,0xd0b98e,0xa98c5d][key%4]
    const tone=.79+.2*rnd(w.seed,910+key)
    const rBase=.00018+rnd(w.seed,1020+key)*.00009
    w.sweep('brush.natural-bristle.'+index++,'bristle',base,points,
      t=>mix(rBase,rEnd,t),
      {n:sides,normal:[0,0,1],grain:.28,light:(t,u)=>tone+.045*Math.sin(u*TAU*2+t*3)})
  }
  for(let b=0;b<bundles;b++){
    const row=Math.floor(b/columns),col=b%columns
    const zBase=columns===1?0:-.0188+.0376*(col/(columns-1))
    const xBase=.0666+row*.00019
    for(let k=0;k<hairsPer;k++){
      const q=7100+b*13+k
      const z=zBase+(rnd(w.seed,q)-.5)*.00115
      const x=xBase+(rnd(w.seed,q+1)-.5)*.00075
      const endZ=Math.max(-.0217,Math.min(.0217,z+(rnd(w.seed,q+2)-.5)*.0032))
      const y=.0059+(.00185*row-.0027)*(1-.68*(z/.021)**2)
      const tip=.00017+.00165*row+.00045*rnd(w.seed,q+7)
      hair(x,y,z,.1132,tip,endZ*1.073,q,false)
    }
  }
  for(let s=0;s<stray;s++){
    const key=9700+s,side=s%2?1:-1
    const z=side*(.0185+rnd(w.seed,key)*.002)
    hair(.067+rnd(w.seed,key+20)*.003,.0056+rnd(w.seed,key+21)*.0008,z,
      .1132,0,side*(.0224+rnd(w.seed,key+22)*.0012),key,true)
  }
}

function brushBristleBody(w){
  const cols=w.detail(18,12,9),rows=w.detail(3,3,2),sides=w.detail(8,6,6)
  // Bristles are clamped at the sleeve. Tufts spread and vary in length at
  // the working edge, with isolated hairs protruding beyond the dense mass.
  for(let row=0;row<rows;row++)for(let col=0;col<cols;col++){
    const b=row*cols+col,k=col/(cols-1)*2-1,line=row/(rows-1)
    const z0=.0196*k,z1=.0221*k+(rnd(w.seed,1200+b)-.5)*.00096
    const x0=.0664,x1=.1085+rnd(w.seed,1300+b)*.0057
    const y0=.0059+(line-.5)*.0046*(1-.7*k*k)
    const ry=.00105+rnd(w.seed,1500+b)*.0004
    const y1=ry+line*.0046*(1-.54*k*k)+.00007
    const points=[
      [x0,y0,z0],[.071,y0,z0+.00012*k],
      [mix(x0,x1,.43),mix(y0,y1,.33)+.00028,mix(z0,z1,.29)],
      [mix(x0,x1,.77),mix(y0,y1,.72)+.00014,mix(z0,z1,.71)],
      [x1,y1,z1]
    ]
    const color=[0xb89763,0xd3be91,0xbaa372,0xc3a975,0xd6bb8c][b%5]
    w.sweep('brush.fan-bristle-ridge.'+b,'bristle',color,points,
      t=>[mix(.0245/cols,.026/cols,t),mix(.00172*(1-.45*k*k),ry,t)],{
        n:sides,normal:[0,0,1],grain:.15,flute:.08,
        light:(t,u)=>(.84+.12*Math.sin(u*TAU*3+b*.7+t*2))*(1-.43*smooth(.66,1,t))
      })
  }
}

function brushWornSplitEdge(w){
  const groups=w.detail(10,8,5),fibresPer=w.detail(3,3,2),sides=w.detail(5,4,3)
  for(let b=0;b<groups;b++){
    const z=-.0214+.0428*(b/Math.max(1,groups-1))
    const rootX=.103+rnd(w.seed,1600+b)*.002
    const rootY=.00105+rnd(w.seed,1700+b)*.00025
    for(let k=0;k<fibresPer;k++){
      const spread=(k-(fibresPer-1)/2)*.00105
      const rEnd=.00011+rnd(w.seed,1800+b*4+k)*.000045
      const zEnd=z+spread+(rnd(w.seed,1900+b*4+k)-.5)*.00045
      const points=[[rootX,rootY,z],
        [rootX+.0015,.00072,z+spread*.35],
        [rootX+.0034,.00038,zEnd*.72+z*.28],
        [rootX+.0055,rEnd,zEnd]]
      w.sweep('brush.worn-split-fibre.'+b+'.'+k,'bristle',0x786447,points,
        t=>mix(.00039,rEnd,t),
        {n:sides,normal:[0,0,1],grain:.28,light:(t,u)=>.78+.07*Math.sin(u*TAU*2+b)})
    }
  }
}

function dustBrush(w){
  w.rig='fixed'
  const handle=[
    [-.115,.005904,0],[-.114,.005904,0],[-.112,.005904,0],[-.109,.005904,0],
    [-.105,.005904,0],[-.097,.0077,0],[-.087,.0096,0],[-.073,.0107,0],[-.055,.011,0],
    [-.032,.0105,0],[-.010,.010,0],[.010,.0095,0],[.027,.0085,0],[.039,.0075,0]
  ]
  w.sweep('brush.long-light-wood-handle','wood',0xb08a58,handle,
    (t,i)=>{const r=[.0031,.0051,.00665,.0072,.0072,.00785,.00872,.0092,.0094,.00915,.0086,.0081,.0078,.0075][i];return [r*.82,r]},
    {n:w.detail(14,10,8),normal:[0,1,0],grain:.28,flute:.045,
      light:(t,u)=>.91+.045*Math.sin(u*TAU*4+1)+.025*Math.sin(t*7)})

  // Hand-shaped flattened sleeve; the last radius grows into a rolled ferrule lip.
  const ferrule=[
    [.025,.0092,0],[.037,.0085,0],[.050,.0072,0],[.061,.0062,0],[.067,.0059,0]
  ]
  w.sweep('brush.flattened-ferrule','brass',0x78643e,ferrule,
    t=>{
      const ry=mix(.0077,.00445,t),rz=mix(.010,.0227,smooth(.05,.83,t))
      return [ry,rz]
    },{n:w.detail(18,12,8),normal:[0,1,0],grain:.28,flute:.045,light:.91})
  w.sweep('brush.ferrule-rolled-seam','brass',0x9a8050,
    [[.063,.0061,0],[.0655,.0060,0],[.068,.0059,0]],
    t=>[.00455+.00018*Math.sin(Math.PI*t),.0230+.0004*Math.sin(Math.PI*t)],
    {n:w.detail(18,12,8),normal:[0,1,0],grain:.28,flute:.05,light:1.04})
  bead(w,'brush.ferrule.pin.left','brass',0xb09458,[.038,.01392,-.0060],[.00135,.00125,.00135])
  bead(w,'brush.ferrule.pin.right','brass',0xb09458,[.038,.01392,.0060],[.00135,.00125,.00135])

  brushBristleBody(w)
  brushWornSplitEdge(w)
  for(const s of [-1,1]){
    w.sweep('brush.contact.'+s,'bristle',0x886e4c,
      [[.101,.00136,s*.012],[.107,.00074,s*.012],[.109,.00074,s*.012],[.111,.00074,s*.012],[.112,.00074,s*.012]],
      t=>[.00074,.00126-.00048*t],{n:w.detail(8,6,4),normal:[0,1,0]})
  }
  brushHairs(w)
  return w
}

// Survey tools share the local Writer, use SI coordinates, and remain fixed in
// the hand's rest frame. Broad wooden faces map +U along the grain at 0.28 m.
const grain=.28
const dark=0x262724,cream=0xe6ddc2,red=0xa23b32

function rectXY(w,id,slot,color,x0,x1,y0,y1,z,{reverse=false,light=1}={}){
  w.skin(id,slot,color,1,1,(u,v)=>[
    mix(x0,x1,u),mix(y0,y1,v),z,
    mix(x0,x1,u)/grain,mix(y0,y1,v)/grain,light
  ],{reverse})
}

function rectXZ(w,id,slot,color,x0,x1,z0,z1,y,{reverse=true,light=1}={}){
  // The unflipped X x Z winding points down, so horizontal top faces reverse.
  w.skin(id,slot,color,1,1,(u,v)=>[
    mix(x0,x1,u),y,mix(z0,z1,v),
    mix(x0,x1,u)/grain,mix(z0,z1,v)/grain,light
  ],{reverse})
}

function stakeRing(h,c){
  c=Math.min(c,h*.36)
  return [[-h+c,-h],[h-c,-h],[h,-h+c],[h,h-c],
    [h-c,h],[-h+c,h],[-h,h-c],[-h,-h+c]]
}

function stakeLight(y,seed,side){
  const earth=Math.exp(-(((y-.004)/.041)**2))
  return limit(.96-.49*earth+(rnd(seed,side+20)*.045-.0225))
}

function stakeSide(w,id,slot,color,a,b,side,seed){
  const steps=w.detail(3,2,1)
  w.skin(id,slot,color,1,steps,(u,t)=>{
    const y=mix(a[0],b[0],t),h=mix(a[1],b[1],t)
    const ring=stakeRing(h,Math.min(.0022,h*.20)),A=ring[side],B=ring[(side+1)%8]
    const edgeLength=Math.hypot(A[0]-B[0],A[1]-B[1])
    return [mix(A[0],B[0],u),y,mix(A[1],B[1],u),
      y/grain+.285,edgeLength*u/grain+side*.124,stakeLight(y,seed,side)]
  },{reverse:true})
}

function stakeTop(w){
  for(const [name,y,r,b,reverse] of [['cap',.499935,.017,.0022,false],['point',-.15,.0005,.0001,true]]){
    const ring=stakeRing(r,b)
    w.skin('stake.head.'+name,reverse?'wood':'paint',reverse?0x664a33:0xac4132,8,1,(u,v)=>{
      const k=Math.min(7,Math.floor(u*8)),t=u*8-k,a=ring[k],d=ring[(k+1)%8]
      const x=mix(a[0],d[0],t)*v,z=mix(a[1],d[1],t)*v
      return [x,y,z,x/.11,z/.11,.83+.17*v]
    },{centre:true,reverse})
  }
  if(w.lod==='far')return
  // Small chips expose the fibres at the driven end, on the four leading edges.
  for(let i=0;i<4;i++){
    const a=TAU*i/4
    for(let k=0;k<w.detail(9,4,0);k++){
      const d=j=>rnd(w.seed,3500+100*i+7*k+j)
      const off=(d(0)-.5)*.028,extent=.0004+.0014*d(1)
      const y0=.493-.008*d(2)**2,H=.0008+.00235*d(3)
      w.skin('stake.bruise.'+i+'.'+k,'wood',k%3?0xb3804d:0x754533,10,1,(u,v)=>{
        const q=TAU*u,t=v*(1+.21*Math.cos(3*q+i))
        const x=off+extent*Math.cos(q)*t,y=y0+H*Math.sin(q)*t,z=.01859
        return [x*Math.cos(a)-z*Math.sin(a),y,x*Math.sin(a)+z*Math.cos(a),y/grain,x/grain,.75+.13*v]
      },{centre:true,seam:true,reverse:true})
    }
  }
  for(let i=0;i<w.detail(8,3,0);i++){
    const a=TAU*rnd(w.seed,57+i),l=.0023+.008*rnd(w.seed,312+i)
    w.skin('stake.check.'+i,'wood',0x56352a,1,4,(u,t)=>{
      const r=.0163-l*t,d=(u-.5)*(.00024*(1-t)+.000063)
      return [Math.sin(a)*r+.00032*Math.sin(i+6*t)+Math.cos(a)*d,.5,
        Math.cos(a)*r-Math.sin(a)*d,u,t,.94]
    })
  }
}

function surveyStake(w){
  const seed=w.seed,profiles=[
    [-.15,.0005],[-.052,.019],[-.006,.019],[.038,.019],[.08,.019],[.4,.019],[.404,.0185],[.497,.0185],[.499935,.017]
  ]
  for(let k=0;k<profiles.length-1;k++){
    const a=profiles[k],b=profiles[k+1],paint=b[0]>.4
    for(let side=0;side<8;side++)stakeSide(w,
      'stake.'+(paint?'redHead':'shaft')+'.'+k+'.'+side,
      paint?'paint':'wood',paint?red:0xbb8957,[a[0],a[1],Math.min(.0022,a[1]*.2)],
      [b[0],b[1],Math.min(.0022,b[1]*.2)],side,seed)
  }
  stakeTop(w)
  w.sweep('stake.tie.collar','steel',0x959084,[[0,.345,.0186],[0,.345,.0202]],.0048,{n:w.detail(16,12,8)})

  // A forged wire eye lies in the YZ plane: its clear opening axis is +X.
  const eye=path(w.detail(32,20,12),t=>[
    0,.345+.011*Math.cos(t*TAU),.034+.011*Math.sin(t*TAU)
  ])
  w.sweep('stake.tie.eye','steel',0x77756b,eye,.0017,{
    n:w.detail(8,6,5),normal:[1,0,0],closed:true,cap:false,grain
  })
  w.sweep('stake.tie.screw','steel',0x77756b,
    [[0,.345,.013],[0,.345,.025]],.0018,
    {n:w.detail(8,6,4),normal:[1,0,0],grain})
}

function staffSection(hx,hz,b){
  return [[-hx+b,-hz],[hx-b,-hz],[hx,-hz+b],[hx,hz-b],
    [hx-b,hz],[-hx+b,hz],[-hx,hz-b],[-hx,-hz+b]]
}

function staffBody(w){
  const hx=.025,hz=.009,profile=staffSection(hx,hz,.0012)
  for(let i=0;i<8;i++){
    const a=profile[i],b=profile[(i+1)%8],front=i===4
    const edge=Math.hypot(b[0]-a[0],b[1]-a[1])
    w.skin('staff.body.edge.'+i,front?'paint':'wood',front?cream:0x8e7049,
      1,w.detail(24,12,5),(u,v)=>{
        const x=mix(a[0],b[0],u),z=mix(a[1],b[1],u),y=v
        const wear=.94+(rnd(w.seed,80+i)*.04)
        return [x,y,z,y/grain,edge*u/grain,wear]
      },{reverse:true})
  }
  // End grain closes the chamfered section without extending past one metre.
  for(const [name,y,reverse] of [['foot',0,true],['top',1,false]]){
    w.skin('staff.body.'+name,'wood',0x8e7049,8,1,(u,v)=>{
      const k=Math.min(7,Math.floor(u*8)),t=u*8-k,a=profile[k],b=profile[(k+1)%8]
      return [mix(mix(0,a[0],v),mix(0,b[0],v),t),y,
        mix(mix(0,a[1],v),mix(0,b[1],v),t),u*.13,v*.04,.86]
    },{reverse,centre:true})
  }
}

function digitParts(char){
  return ({
    '0':['a','b','c','d','e','f'],'1':['b','c'],
    '2':['a','b','g','e','d'],'3':['a','b','g','c','d'],
    '4':['f','g','b','c'],'5':['a','f','g','c','d'],
    '6':['a','f','g','e','c','d'],'7':['a','b','c'],
    '8':['a','b','c','d','e','f','g'],'9':['a','b','c','d','f','g']
  })[String(char)]||[]
}

function frontDigit(w,id,char,cx,cy,z,color,{width=.0065,height=.011,thick=.00072}={}){
  const half=height/2,mid=cy,lo=cy-half,hi=cy+half
  const left=cx-width/2,right=cx+width/2
  const boxes={
    a:[left+thick,right-thick,hi-thick,hi],
    g:[left+thick,right-thick,mid-thick/2,mid+thick/2],
    d:[left+thick,right-thick,lo,lo+thick],
    f:[left,left+thick,mid+thick/2,hi-thick],
    b:[right-thick,right,mid+thick/2,hi-thick],
    e:[left,left+thick,lo+thick,mid-thick/2],
    c:[right-thick,right,lo+thick,mid-thick/2]
  }
  for(const s of digitParts(char))rectXY(w,id+'.'+s,'paint',color,...boxes[s],z)
}

function topDigit(w,id,char,cx,cz,color,{width=.0035,height=.00545,thick=.00069}={}){
  const half=height/2,left=cx-width/2,right=cx+width/2,lo=cz-half,hi=cz+half,mid=cz
  const boxes={
    a:[left+thick,right-thick,lo,lo+thick],
    g:[left+thick,right-thick,mid-thick/2,mid+thick/2],
    d:[left+thick,right-thick,hi-thick,hi],
    f:[left,left+thick,lo+thick,mid-thick/2],
    b:[right-thick,right,lo+thick,mid-thick/2],
    e:[left,left+thick,mid+thick/2,hi-thick],
    c:[right-thick,right,mid+thick/2,hi-thick]
  }
  for(const s of digitParts(char))rectXZ(w,id+'.'+s,'paint',color,...boxes[s],.004)
}

function levelStaff(w){
  staffBody(w)
  const z=.0092
  // Two five-centimetre E units per decimetre. Each filled arm and each
  // white gap is exactly one centimetre high. The right edge is the fine scale.
  for(let dm=0;dm<10;dm++){
    const y=dm*.1,ink=dm%2?red:dark,id='staff.E.'+dm
    for(const half of [0,1]){
      const foot=y+half*.05
      const x0=half?-.0045:-.022,x1=half?.0005:-.017
      rectXY(w,id+'.spine.'+half,'paint',ink,x0,x1,foot,foot+.05,z)
      for(const row of [0,2,4]){
        const left=half?-.022:x1,right=half?x0:.0005
        rectXY(w,id+'.bar.'+half+'.'+row,'paint',ink,left,right,foot+.01*row,foot+.01*(row+1),z)
      }
    }
    frontDigit(w,'staff.decimetre.'+dm,String(dm),.0093,y+.026,z+.00015,ink,
      {width:.0098,height:.018,thick:.00175})
  }
  // The 101 centimetre ticks keep a true one-metre datum; long marks are 10 cm.
  for(let cm=0;cm<=100;cm++){
    const y=cm/100,major=cm%10===0,mid=cm%5===0
    const len=major?.005:mid?.0035:.002,h=major?.0011:mid?.00075:.00048
    const yc=cm===100?1-h/2:Math.max(h/2,y)
    rectXY(w,'staff.cm.'+cm,'paint',dark,.021-len,.021,yc-h/2,yc+h/2,z+.0001)
  }
  frontDigit(w,'staff.metre.one','1',.0125,.986,z+.00015,dark,
    {width:.0058,height:.008,thick:.00065})
  // End bands show from the marked face; side strips carry them around the staff.
  for(const [end,y0,y1] of [['foot',0,.018],['top',.982,1]]){
    for(const [side,x0,x1] of [['left',-.0238,-.0223],['right',.0223,.0238]])
      rectXY(w,'staff.faceCap.'+end+'.'+side,'steel',0x696b66,x0,x1,y0,y1,z+.00015)
  }
  for(const x of [-.025,.025])for(const [i,a,b] of [[0,0,.018],[1,.982,1]]){
    w.skin('staff.endCap.'+i+'.'+(x<0?'left':'right'),'steel',0x696b66,1,1,
      (u,v)=>[x+Math.sign(x)*.00011,mix(a,b,v),mix(-.0078,.0078,u),mix(a,b,v)/grain,u*.056],
      {reverse:x>0})
  }
}

function photoProfile(h,w,b){
  return [[b,-w/2],[h-b,-w/2],[h,-w/2+b],[h,w/2-b],
    [h-b,w/2],[b,w/2],[0,w/2-b],[0,-w/2+b]]
}

function photoScale(w){
  const length=.30,width=.035,height=.0039,bevel=.00035,profile=photoProfile(height,width,bevel)
  // Eight slight chamfers form the full, supported edge of the wooden strip.
  for(let i=0;i<8;i++){
    if(i===2)continue // Printed centimetre blocks and the numeral rail close this edge.
    const a=profile[i],b=profile[(i+1)%8],edge=Math.hypot(b[0]-a[0],b[1]-a[1])
    w.skin('photoScale.body.edge.'+i,'wood',0x8b6a43,1,w.detail(24,12,5),(u,v)=>[
      mix(-length/2,length/2,u),mix(a[0],b[0],v),mix(a[1],b[1],v),
      mix(-length/2,length/2,u)/grain,edge*v/grain,.87+(rnd(w.seed,100+i)*.04)
    ],{reverse:true})
  }
  for(const x of [-length/2,length/2]){
    w.skin('photoScale.body.end.'+(x<0?'left':'right'),'wood',0x8b6a43,8,1,(u,v)=>{
      const k=Math.min(7,Math.floor(u*8)),t=u*8-k,a=profile[k],b=profile[(k+1)%8]
      return [x,mix(mix(.002,a[0],v),mix(.002,b[0],v),t),
        mix(mix(0,a[1],v),mix(0,b[1],v),t),u*.13,v*.05,.82]
    },{centre:true,reverse:x>0})
  }

  // Coarser reverse for long shots. Keep both zero edges coincident.
  for(let i=0;i<6;i++){
    const x=-.15+i*.05
    rectXZ(w,'photoScale.reverse.'+i,'paint',i%2?cream:red,x,x+.05,-.014,.014,-.00006,{reverse:false})
  }
  for(let i=1;i<60;i+=2){
    const x=-.15+i*.005
    rectXZ(w,'photoScale.half.'+i,'paint',dark,x-.00013,x+.00013,.0162,.01715,.004)
  }
  // One-centimetre alternating blocks and a narrow ivory rail for the digits.
  for(let cm=0;cm<30;cm++){
    const x0=-.15+cm*.01,x1=x0+.01
    rectXZ(w,'photoScale.block.'+cm,'paint',cm%2?cream:dark,x0,x1,
      -width/2+bevel,.0075,height)
  }
  rectXZ(w,'photoScale.numberRail','paint',cream,-.15,.15,.0075,width/2-bevel,height)

  // Centimetre, five-centimetre, and decimetre marks are cut into the rail.
  for(let cm=1;cm<30;cm++){
    const x=-.15+cm*.01,major=cm%10===0,mid=cm%5===0
    const len=major?.0027:mid?.0023:.0016,thick=major?.0007:mid?.0005:.00034
    const xx=x-thick/2
    rectXZ(w,'photoScale.tick.'+cm,'paint',dark,xx,xx+thick,
      width/2-bevel-len,width/2-bevel,.004)
  }
  for(const cm of [0,5,10,15,20,25,30]){
    const label=String(cm),step=.0042,span=(label.length-1)*step,center=-.15+cm*.01
    // Keep endpoint numerals inside the rule while their tick remains exact.
    const cx=limit((center+.142)/.284)*.284-.142
    for(let i=0;i<label.length;i++)topDigit(w,
      'photoScale.label.'+cm+'.'+i,label[i],cx-span/2+i*step,.01092,dark)
  }
  // Short perpendicular subdivisions at the zero end for millimetre work.
  if(w.lod!=='far') for(let i=1;i<50;i++){
    if(i%5===0)continue
    const x=-.15+i*.001
    rectXZ(w,'photoScale.mm.'+i,'paint',dark,x-.00008,x+.00008,.01655,.01715,.004)
  }
  // Folded metal shoes protect the measuring ends. Only the return
  // projects onto the painted face, clear of the terminal numerals.
  for(const s of [-1,1]) for(let i=0;i<8;i++){
    if(i===2)continue
    const a=profile[i],b=profile[(i+1)%8]
    w.skin('photoScale.shoe.'+s+'.'+i,'steel',0x82766a,1,1,(u,v)=>[
      s*(.15-.003*u),.002+1.035*(mix(a[0],b[0],v)-.002),mix(a[1],b[1],v)*1.006,u*.01,v*.08
    ],{reverse:s<0,wear:.56})
  }
  if(w.lod!=='far') for(const s of [-1,1]) for(const side of [-1,1]){
    w.skin('photoScale.pin.'+s+'.'+side,'steel',0xc7baa0,10,1,(u,v)=>[
      s*.1485+.00065*v*Math.cos(u*TAU),.002+.00065*v*Math.sin(u*TAU),
      side*(width/2+.00018),u,v
    ],{centre:true,reverse:side>0,wear:.65})
  }
  // Short red end slashes remain within the 300 mm span.
  for(const [i,x] of [-.15,.147].entries())
    rectXZ(w,'photoScale.redEnd.'+i,'paint',red,x,x+.003,
      -width/2+bevel,width/2-bevel,.004)
}

const stone=[0x978169,0xa48d76,0x806248,0x846a54,0x46392d,0x654935,0xb49f80,0x72685a,0x564f45]
const loam=[0x927057,0x856347,0x93724f,0x7c5e46,0x967351]

function gravel(w,id,color,seed,x,y,z,rx,ry,rz,phi,coarse){
  const n=coarse?w.detail(16,10,7):w.detail(7,5,4)
  const m=coarse?w.detail(9,6,4):w.detail(4,3,2)
  const c=Math.cos(phi),s=Math.sin(phi),phase=rnd(seed,54)*TAU
  w.skin(id,'soil',color,n,m,(u,v,i,j)=>{
    const a=TAU*u,t=(v-.5)*Math.PI
    const radius=1+.088*Math.sin(3*a+phase+t)+.11*Math.cos(5*a+.6*phase-t)+.041*Math.cos(7*a-2*t)
    const r=(j===0||j===m)?0:Math.pow(Math.cos(t),coarse?.61:.82)*radius
    const dx=r*Math.cos(a)*rx,dz=-r*Math.sin(a)*rz
    const px=x+c*dx-s*dz,pz=z+s*dx+c*dz
    const h=y+Math.sin(t)*ry*(1+.11*r*Math.sin(2*a+t))+.17*dx-.05*dz
    return [px,h,pz,px/.105+h/.17,pz/.105,.55+.54*v+.11*Math.cos(a*4+phase)*r]
  },{seam:true,poles:true})
}

// Irregular fragments have a slipped, gently curved exterior, a darker
// interior and a broken edge exposing the fired core. Their bulk is embedded.
function sherd(w,id,seed,x,y,z,rx,rz,phi,color,band){
  const n=w.detail(26,16,10),seg=w.detail(7,5,3),c=Math.cos(phi),s=Math.sin(phi)
  const P=path(n,(_,i)=>{
    const a=TAU*(i%n)/n
    const r=.83+.11*Math.sin(3*a+seed)+.08*Math.sin(5*a+seed*.8)+.12*rnd(seed,47*(i%n))
    return [r*rx*Math.cos(a),-r*rz*Math.sin(a)]
  })
  const at=(i,t,depth)=>{
    const [dx,dz]=P[i],a=dx*t,b=dz*t
    const slope=.19*a+.14*b-5.3*b*b
    const f=.0064*(depth-.5)
    const px=x+c*a-s*b,pz=z+s*a+c*b
    return [px,y+slope+f,pz,(a+.5*rx)/.14,(b+.5*rz)/.14]
  }
  for(const j of [0,1]){
    w.skin(id+(j?'.slip':'.back'),'sherd',j?color:0x9c6546,n,seg,(u,t,i)=>{
      const [x0,y0,z0,U,V]=at(i,t,j),v=P[i][1]*t/rz
      const ring=band?.33*smooth(.0,.10,v)*smooth(.68,.55,v):0
      const score=band?Math.exp(-((v-.41)**2)*240):0
      return [x0,y0-.00048*score*j,z0,U,V,.95-.13*t**4-ring-.27*score+.045*Math.cos(31*t+4*i)]
    },{seam:true,centre:true,reverse:!!j})
  }
  w.skin(id+'.break','sherd',0xca8b62,n,3,(u,v,i,j)=>{
    const t=j===0||j===3?1:1+.021*rnd(seed,i%n)
    return [...at(i,t,v),(.76+.23*rnd(seed,i%n+80))*(j===1?.71:1)]
  },{seam:true})
}

// A broken rim preserves its thrown curvature along the surviving lip.
// The two fracture faces are connected to the same section stations as the slip.
function rimFragment(w,seed,cx,y,cz,phi){
  const n=w.detail(26,16,10),s=Math.sin(phi),c=Math.cos(phi)
  const rows=[
    [-.026,-.0046,.0023,.76],[-.021,-.0041,.0026,.90],[-.015,-.0031,.0036,.98],
    [-.010,-.0022,.0042,.91],[-.007,-.0012,.0049,.97],[-.004,-.0004,.0055,.79],
    [-.002,.0001,.0059,.58],[.000,.0004,.0055,.65],[.002,.0006,.0065,1.02],
    [.006,.0014,.0072,1.04],[.010,.0024,.0076,.95],[.011,.0023,.0081,.73],
    [.012,.0015,.0094,.86],[.014,.0008,.0112,1],[.017,.0005,.0118,1.05],
    [.020,.0012,.0113,1.06],[.022,.0031,.0093,.91],[.023,.0052,.0072,.76]
  ]
  const last=rows.length-1
  const at=(i,j,t)=>{
    const [z0,lo,hi,shade]=rows[j],u=i/n
    const radius=.145+z0
    const flake=(rnd(seed,33+j)-.5)*.064
    const a=mix(-.29+(.021-z0)*1.45+flake,.297-(.02-z0)*3.95+flake*.8,u)
    const x=radius*Math.sin(a)
    const z=z0+(j===0?.009*(rnd(seed,967+i)-.5):0)
    const h=y+mix(lo,hi,t)-radius*(1-Math.cos(a))+.065*x+.00026*Math.sin(74*a)
    return [cx+c*x-s*z,h,cz+s*x+c*z,x/.11,z/.11,shade*(.73+.27*t)]
  }
  for(const k of [0,1]){
    w.skin(k?'rim.exterior':'rim.interior','sherd',k?0xb96c47:0x864b35,n,last,
      (u,v,i,j)=>at(i,j,k),{reverse:!!k})
    w.skin('rim.cut.'+k,'sherd',0xca916e,3,last,(t,v,i,j)=>{
      const p=at(n*k,j,t)
      p[5]=.59+.25*rnd(seed,j+25)+(i===0||i===3?.24:0)
      return p
    },{reverse:!k})
    w.skin(k?'rim.lip':'rim.break','sherd',k?0xc27a51:0xbb7d57,n,2,(u,t,i)=>at(i,k*last,t),{reverse:!k})
  }
}

function contents(w){
  const round=w.plan.kind==='digBucket',seed=w.seed+(round?141:121)
  const R=innerRadius(b.full),A=round?R:m.length/2-m.end,B=round?R:m.depth/2-m.side
  const p=TAU*rnd(seed,6)
  const edge=(x,z)=>round?Math.hypot(x/A,z/B):Math.max(Math.abs(x/A),Math.abs(z/B))
  function lift(x,z){
    const t=edge(x,z)
    const a=.003*Math.sin(44*x+p)*Math.cos(38*z+p)+.0023*Math.sin(62*z+23*x+2*p)
    const b=.0012*Math.cos(104*x-87*z)+.00126*Math.sin(187*x+43*z)+.00085*Math.cos(289*z-134*x)
    return (smooth(1,.84,t))*(.005*(1-t*t)+a+b)
  }
  const shade=(x,z,noise)=>{
    const bank=smooth(.79,1,edge(x,z))
    const damp=.11*Math.sin(36*x+44*z+p)+.06*Math.cos(89*x-61*z)
    return [x,lift(x,z)+noise*.0022*smooth(1,.91,edge(x,z)),z,x/.107,z/.107,
      .93-.4*bank+damp+.38*noise,.06*Math.sin(74*x+85*z)]
  }
  w.rig='sediment'
  const color=loam[Math.floor(rnd(seed,40)*loam.length)]
  if(round){
    const count=w.detail(112,60,32),steps=w.detail(34,21,10)
    w.skin('soil.surface','soil',color,count,steps,(u,v,i,j)=>{
      const r=(A+.00028)*v
      return shade(r*Math.cos(u*TAU),-r*Math.sin(u*TAU),j===0?0:rnd(seed,557*j+i%count)-.5)
    },{seam:true,centre:true,reverse:true})
  }else{
    w.skin('soil.surface','soil',color,w.detail(66,36,16),w.detail(46,25,11),
      (u,v,i,j)=>shade((2*u-1)*(A+.00015),(1-2*v)*(B+.00015),rnd(seed,800*i+j)-.5))
  }
  const parcels=[]
  const total=w.detail(190,73,21)
  const finds=round?[[.013,-.024,.034,.023,.8],[-.046,.029,.026,.015,-.4],[.056,.034,.032,.018,2.1]]:
    [[-.091,.017,.056,.031,-.28],[.047,-.044,.049,.039,.73],[.083,.058,.038,.026,-.42],[-.024,.064,.021,.015,2.8],[-.077,-.064,.023,.016,1.3]]
  for(let i=0;i<total;i++){
    const a=k=>rnd(seed,1800+i*13+k)
    const r=i<8?.010+.009*a(1):.0012+.0068*a(1)**2
    const rx=r,rz=r*(.43+.58*a(3)),ry=r*(.30+.44*a(4))
    let point
    for(let k=0;k<16;k++){
      const d=q=>rnd(seed,7200+i*87+2*k+q)
      const x=(d(0)*2-1)*(A-.009),z=(d(1)*2-1)*(B-.009)
      if(edge(x,z)+r*1.27/Math.min(A,B)>.99)continue
      if(i<14&&finds.some(([px,pz,w,h])=>Math.hypot(x-px,z-pz)<.85*Math.max(w,h)+r))continue
      if(parcels.some(([px,pz,pr])=>(x-px)**2+(z-pz)**2<(.88*(pr+r))**2))continue
      point=[x,z,r];break
    }
    if(!point)continue
    parcels.push(point)
    const [x,z]=point
    gravel(w,'grain.'+i,stone[Math.floor(a(6)*stone.length)],seed+i,x,lift(x,z)-ry*.09,z,rx,ry,rz,a(5)*TAU,i<8)
  }
  w.rig='finds'
  for(let i=0;i<finds.length;i++){
    const [x,z,rx,rz,rot]=finds[i],k=seed+108*i
    if(!round&&i===0){rimFragment(w,k,x,lift(x,z)+.0023,z,rot);continue}
    const y=lift(x,z)+.0018+rx*.048
    sherd(w,'fragment.'+i,k,x,y,z,rx,rz,rot+.35*(rnd(k,23)-.5),
      [0xb76945,0x75584b,0xb57d57,0xa69170,0xb68363][i],i===0||i===2)
  }
  w.rig='fixed'
}

const soil=[0x67452d,0x855937,0x93724f,0x483424,0x725039,0xad875a,0x553f2e]
const mark=(a,t)=>a[Math.min(a.length-1,Math.floor(t*a.length))]

// Interpolate the actual two source triangles of a sweep cell. The deposit
// follows the blade crown and ferrule taper even on the coarser meshes.
function surface(w,id,wrap=false){
  const {p,nu,nv}=w.parts.find(p=>p.id===id),stride=nu+1
  return (u,v,h)=>{
    const a=nu*(wrap?u-Math.floor(u):limit(u)),b=nv*limit(v)
    const i=Math.min(nu-1,Math.floor(a)),j=Math.min(nv-1,Math.floor(b))
    const s=a-i,t=b-j,off=3*(j*stride+i)
    const point=k=>{
      const A=p[off+k],B=p[off+k+3],C=p[off+k+3*stride],D=p[off+k+3*stride+3]
      return s+t<=1?A+(B-A)*s+(C-A)*t:D+(C-D)*(1-s)+(B-D)*(1-t)
    }
    const dx=k=>p[off+3+k]-p[off+k],dy=k=>p[off+3*stride+k]-p[off+k]
    const x=dx(1)*dy(2)-dx(2)*dy(1),y=dx(2)*dy(0)-dx(0)*dy(2),z=dx(0)*dy(1)-dx(1)*dy(0)
    const r=h/(Math.hypot(x,y,z)||1)
    return [point(0)+r*x,point(1)+r*y,point(2)+r*z]
  }
}

function granule(w,id,at,u,v,a,b,h,c,seed,detailed=false){
  if(rnd(seed,1306)>w.level*1.25)return
  const n=detailed?w.detail(13,8,5):w.detail(7,5,4),m=detailed?w.detail(6,4,3):3
  const p=rnd(seed,21)*TAU
  // Paper-thin splashes close against the underlying board. A shallow fan
  // keeps their broken outline without a second, buried side.
  if(h<.00027&&!detailed){
    w.skin('grit.'+id,'soil',c,n,1,(s,t)=>{
      const q=TAU*s,r=t*(.84+.18*Math.cos(3*q+p)+.12*Math.sin(5*q+p))
      const pt=at(u+a*r*Math.cos(q),v+b*r*Math.sin(q),h*(1-.98*t))
      return [...pt,(pt[0]+pt[1]*.45)*27,(pt[2]+pt[1]*.83)*27,1-.34*t]
    },{seam:true,centre:true,reverse:true})
    return
  }
  w.skin('grit.'+id,'soil',c,n,m,(s,t,i,j)=>{
    const q=s*TAU,lat=(t-.5)*Math.PI
    const irregular=.89+.13*Math.cos(q*3+p)+.12*Math.sin(q*5+p*3)+.072*Math.sin(7*q+lat)
    const r=(j===0||j===m)?0:irregular*Math.cos(lat)**.76
    const du=r*a*Math.cos(q),dv=r*b*Math.sin(q)
    const height=h*(Math.sin(lat)*(j>m/2?.90:.23)+.045+.15*r*Math.cos(q*3+lat+p))
    const pt=at(u+du,v+dv,height)
    return [...pt,(pt[0]+pt[1]*.45)*27,(pt[2]+pt[1]*.83)*27,.62+.45*t+.09*Math.sin(p+q*3)*r]
  },{seam:true,poles:true})
}

// A tapered ribbon at the contact line. Both sides track the underlying
// surface independently, so the ends of a dragged mark cannot float.
function stroke(w,id,at,u,v,du,dv,wu,wv,c,seed,lift=.000046){
  if(rnd(seed,1306)>w.level*1.25)return
  const n=w.detail(9,5,3),phase=TAU*rnd(seed,37)
  const rev=wu*dv-wv*du<0
  w.skin('trace.'+id,'soil',c,1,n,(s,t)=>{
    const f=1-Math.abs(2*t-1)
    const d=(s-.5)*(.08+Math.sqrt(f)*(.84+.27*Math.sin(phase+t*17)))+.24*Math.sin(phase+7*t)
    const point=at(u+du*t+wu*d,v+dv*t+wv*d,lift)
    return [...point,point[0]*15+point[1]*6,point[2]*20+point[1]*17,.72+.24*s+.13*f]
  },{reverse:rev})
}

function onBlade(w){
  const plane=surface(w,'trowel.blade.face'),tang=surface(w,'trowel.cranked-tang',true)
  const handle=surface(w,'trowel.turned-wood-grip',true)
  const s=w.seed
  for(let i=0;i<w.detail(122,42,0);i++){
    const d=j=>rnd(s,511+i*23+j)
    const side=i%4?1:-1,k=i%7
    if(k===5){
      // Crumbs on the upper surface of the bent shank, below the hand.
      granule(w,'tang.'+i,tang,.5*d(0)+.03,.095+d(1)*.28,.031+d(2)*.049,
        .004+d(3)*.020,.00037+.00098*d(4),mark(soil,d(5)),s+i)
    }else{
      const r=d(0)**2
      const u=.50+side*(.10+.26*d(1)),v=.041+r*(i%3?.38:.66)
      const lump=i%9===0&&v<.48,rad=lump?.041+.024*d(2):.006+.026*d(2)**2
      const c=mark(soil,d(5)**1.35)
      granule(w,'blade.'+i,plane,u,v,rad,rad*(.32+.41*d(3)),lump?.00105+.0020*d(4):.00018+.00095*d(4),c,s+i,lump)
      if(lump&&w.lod==='near')for(let j=0;j<4;j++){
        const f=.006+.010*d(j+6),x=u+(d(11+j)-.5)*.15,y=v+.014+.06*d(16+j)
        granule(w,'crumb.'+i+'.'+j,plane,x,y,f,f*.57,.00044+.00067*d(j+19),
          mark(soil,d(21+j)),s+i*31+j)
      }
    }
  }
  for(let i=0;i<w.detail(66,19,0);i++){
    const d=j=>rnd(s,4200+i*13+j)
    const u=.036+.89*d(1),v=.04+.56*d(2)
    if(i%6===0){
      stroke(w,'pommel.'+i,handle,d(4),.26+d(1)*.44,.023*(d(2)-.5),.03+.086*d(3),.002+.003*d(5),0,
        i%4?0xca8555:0x492c1b,s+i,.000062)
    }else{
      const bright=i%3===0,t=.04+.28*d(3)
      const stop=Math.max(.012,Math.min(.988,u+(u-.5)*t*.55+(d(4)-.5)*.045))
      stroke(w,'steel.'+i,plane,u,v,stop-u,t,.0023+.006*d(5),0,
        bright?0xe0d4b8:i%2?0x594731:0x97805d,s+i,.000027)
    }
  }
}

function onBrush(w){
  const s=w.seed,wood=surface(w,'brush.long-light-wood-handle',true)
  const brass=surface(w,'brush.flattened-ferrule',true)
  for(let i=0;i<w.detail(75,26,0);i++){
    const d=j=>rnd(s,6810+i*13+j)
    if(i%3===0){
      const u=d(1),v=.06+.80*d(2)
      stroke(w,'ferrule.'+i,brass,u,v,.02*d(5),.028+.086*d(6),.0027+.0048*d(4),0,
        i%2?0xb9a36a:0x513524,s+i,.000031)
    }else{
      const block=i%4===0
      granule(w,'grip.'+i,wood,d(1),.29+.55*d(2),block?.016:.006,.004+.013*d(4),
        .000062+.000083*d(3),i%6?0x694329:0xb9844d,s+i)
    }
  }
  // Small compact plugs held by adjacent tufts, with the darkest particles
  // near the worn tips. No part extends beyond the brush's original fan.
  const cols=w.detail(18,12,9),rows=w.detail(3,3,2)
  for(let k=0;k<cols;k++){
    const at=surface(w,'brush.fan-bristle-ridge.'+((rows-1)*cols+k),true)
    const n=w.detail(5,2,0)
    for(let i=0;i<n;i++){
      const d=j=>rnd(s,5612+103*k+i*7+j)
      const t=.61+.34*d(0)
      granule(w,'tuft.'+k+'.'+i,at,.64+.22*d(1),t,.035+.079*d(2),.011+.028*d(3),
        .00017+.00050*d(4),mark([0x4b3324,0x765034,0x52391d,0x876542],d(5)),s+7*k+i)
    }
  }
}

function onTray(w){
  const s=w.seed,h=m.height,L=m.length/2,B=m.depth/2
  for(const sign of [-1,1]){
    const side=(u,v,d)=>[sign*u,v,sign*(B+d)]
    const end=(u,v,d)=>[sign*(L+d),v,-sign*u]
    const floor=(u,v,d)=>[u,m.floor+d,-v]
    const label=sign+'.'
    for(let i=0;i<w.detail(88,31,0);i++){
      const d=j=>rnd(s,8305+sign*2100+i*17+j)
      const wall=i%3?side:end,span=i%3?.179:.128
      const x=(d(1)*2-1)*span,y=.0036+.051*(d(2)**2)
      const r=.00043+.00235*d(3)**2
      granule(w,'mud.'+label+i,wall,x,y,r,r*(.58+.46*d(5)),.000085+.00013*d(6),
        mark(soil,d(4)),i+s)
      if(i%3===0){
        const edge=i%2===0
        const dx=edge?.169+.014*d(4):.010+.167*d(6)
        const dz=edge?(d(8)*2-1)*.117:(i%4?1:-1)*(.108+.010*d(7))
        granule(w,'bed.'+label+i,floor,sign*dx,dz,.0016+.0025*d(1),.0014+.0027*d(2),
          .0005+.0027*d(5),mark(soil,d(8)),i+s*2)
      }
    }
    for(let i=0;i<w.detail(55,23,0);i++){
      const d=j=>rnd(s,2020+sign*750+i*13+j)
      const f=i%3?side:end
      const span=i%3?.16:.108
      const x=(2*d(1)-1)*span,y=.005+.047*d(2)
      const split=i%5===0,light=i%7===0
      stroke(w,'drag.'+label+i,f,x,y,.005+.019*d(3),.00042*(d(7)-.5),
        0,.00022+.00091*d(4),light?0xd4ad7e:split?0x764b27:0x966b40,s+i,.00008)
      if(i%4===0){
        const run=.002+.008*d(3)
        stroke(w,'run.'+label+i,f,x+.008*(d(8)-.5),y+run+.003,(d(4)-.5)*.0028,-run,
          .00043+.0011*d(5),0,0x996c49,i,.000085)
      }
    }
    for(const z of [-1,1]){
      // Radial checks start at the actual end nails and run along the grain.
      for(let j=0;j<3;j++){
        const y=.017+j*.0385
        stroke(w,'nail.'+label+z+'.'+j,end,z*.129,y,-z*(.013+.018*rnd(s,j+z*13)),
          .0012*Math.sin(s+j),0,.00065,0x5d3924,j+s,.000092)
      }
    }
    // A hand lifted the loaded crate by the upper edge. Partly overlapping
    // finger drags darken the short board but never close the aperture.
    for(let i=0;i<w.detail(35,12,0);i++){
      const d=j=>rnd(s,4008+sign*80+i*11+j),finger=i%4
      const u=(finger-1.5)*.019+.014*(d(1)-.5),v=.094+.004*d(2)
      stroke(w,'print.'+label+i,end,u,v,-.0035+.0024*d(3),.002+.006*d(4),
        .0008+.0016*d(6),0,i%3?0xa5744f:0xb48b60,i,.000062)
    }
    for(let i=0;i<w.detail(18,8,0);i++){
      const d=j=>rnd(s,1271+sign*43+i*7+j)
      const u=(d(0)-.5)*.34
      const x=.170
      stroke(w,'knock.'+label+i,side,i%4?u:(i%3?x:-x)*.9,h-.0011-.003*d(2),
        .004+.007*d(3),-.0007*d(4),0,.0009,i%2?0x805331:0xcfa474,i+s,.00009)
    }
  }
}

function onBucket(w){
  for(let i=0;i<w.detail(78,22,0);i++){
    const d=j=>rnd(w.seed,31*i+111+j)
    const a=TAU*d(1),y=.017+.059*d(2)**2,b=.00034+.0023*d(3)
    const face=(u,v,t)=>{
      const r=innerRadius(v)+.0038+t
      return [r*Math.cos(u),v,-r*Math.sin(u)]
    }
    granule(w,'pail.'+i,face,a,y,b/.114,b*(.72+.35*d(4)),.00015+.00089*d(5),mark(soil,d(6)),i)
  }
}

function residue(w){
  if(w.lod==='far')return
  const f={trowel:onBlade,dustBrush:onBrush,findsTray:onTray,digBucket:onBucket}[w.plan.kind]
  if(!f)return
  f(w)
}

// Moving the soil level keeps its buffers. The crust follows the taper of the
// pail and settles flat on the bare floor, and each find is lowered as one piece.
function settling(w,b) {
  const {kind}=w.plan,round=kind==='digBucket',names=new Map()
  const lowest=(...parts)=>Math.min(...parts.map(({p})=>p.reduce((lo,v,i)=>i%3===1?Math.min(lo,v):lo,Infinity)))
  for (const part of w.parts.filter(p=>p.rig==='finds')) {
    const name=part.id.startsWith('rim.')?'rim':part.id.split('.').slice(0,2).join('.')
    names.set(name,[...names.get(name)??[],part])
  }
  const pieces=[...names.values()].map(parts=>({drop:-lowest(...parts),
    start:parts[0].offset,end:parts.at(-1).offset+parts.at(-1).count}))
  const crust=Math.max(.009,-lowest(...w.parts.filter(p=>p.rig==='sediment'))+.00025)
  const depth=Math.max(.015,...pieces.map(p=>p.drop+.00025))
  const reach=round?w.plan.measures.full-w.plan.measures.floor:m.full-m.floor
  const change=(mesh,edit)=>{
    const p=mesh.geometry.attributes.position,rest=p.array.slice()
    let last
    return key=>{
      if (last===key) return
      last=key
      edit(p.array,rest)
      p.needsUpdate=true
      mesh.geometry.computeBoundingBox()
      mesh.geometry.computeBoundingSphere()
    }
  }
  b.bindings.set('sediment',mesh=>{
    let k=1,weight=1
    const update=change(mesh,(out,rest)=>{
      for (let i=0;i<out.length;i+=3) {out[i]=rest[i]*k;out[i+1]=rest[i+1]*weight;out[i+2]=rest[i+2]*k}
    })
    return ({state,level})=>{
      mesh.visible=state.fill>0
      if (!mesh.visible) return
      k=round?innerRadius(level)/innerRadius(w.plan.measures.full):1
      weight=Math.min(1,state.fill*reach/crust)
      update(state.fill)
    }
  })
  b.bindings.set('finds',mesh=>{
    let lift=0
    const index=mesh.geometry.index
    const update=change(mesh,(out,rest)=>{
      for (const {drop,start,end} of pieces) for (let i=start*3+1;i<end*3;i+=3) out[i]=rest[i]+drop*lift
    })
    const ends=pieces.map(({end})=>{let n=0;while (n<index.count&&index.getX(n)<end) n++;return n})
    return ({state})=>{
      const shown=Math.ceil(state.finds*pieces.length)
      mesh.visible=state.fill>0&&shown>0
      mesh.geometry.setDrawRange(0,shown?ends[shown-1]:0)
      if (!mesh.visible) return
      lift=1-Math.min(1,state.fill*reach/depth)
      update(state.fill)
    }
  })
}
// The stake is modelled upright from grade and laid on one hewn face.
const lying=new Matrix4().makeBasis(new Vector3(0,0,1),new Vector3(1,0,0),new Vector3(0,1,0)).setPosition(-.175,.019,0)
const emitters={digBucket,trowel,dustBrush,findsTray,surveyStake,levelStaff,photoScale}
export function emit(builder,plan) {
  const w=new Writer(builder,{patina:marked,slots:{resin:['rubber',.6],soil:['earth',.45],wood:['wood',.45],
    bristle:['cloth',.35],steel:['steel',.45],brass:['brass',.45],paint:['paint',.45],sherd:['clay',.4]}})
  if (plan.kind==='surveyStake') w.frame=lying
  emitters[plan.kind](w)
  if (Object.hasOwn(plan.state,'fill')) {contents(w);settling(w,builder)}
  residue(w)
}
