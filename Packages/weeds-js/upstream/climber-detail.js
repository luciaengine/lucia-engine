import {helpers} from './plants.js'

const {paint,vec,turn}=helpers
const shift=(p,d,s)=>p.clone().addScaledVector(d,s)
const around=(a,x,y)=>x.clone().multiplyScalar(Math.cos(a)).addScaledVector(y,Math.sin(a))

// Adhesion is a close-up detail. These never enter the stand or field tiers.
export function holdfasts(b,kind,sites,support){
  if(kind==='twining')return
  const root=kind==='rootlets',pad=kind==='pads'
  const material=paint(root?0x86582e:0x9ba741,root?0x714228:0xa25b2c,.193,8)
  for(const {site,d,sign,spin} of sites){
    const {p,n,t,u,v,lift}=site
    const axis=u.clone().multiplyScalar(d.x).addScaledVector(v,d.y).normalize()
    const side=vec().crossVectors(n,axis).multiplyScalar(sign)
    const start=t+.018
    if(root||pad){
      const size=pad?.041:.013
      const fork=shift(p,side,size*.42).addScaledVector(n,-lift*.29)
      b.stalk([p,fork],[.00159,.0012],material,0,3,start,p)
      for(let j=-1;j<=1;j++){
        const end=shift(p,side,size*(1.12-.26*Math.abs(j))).addScaledVector(axis,j*size*.61+.006*Math.cos(spin))
          .addScaledVector(n,.0031-lift)
        support.constrain(end,site,pad?.00212:.001)
        const elbow=support.constrain(fork.clone().lerp(end,.52).addScaledVector(axis,.0031*j),site,.002)
        b.stalk([fork,elbow,end],[.00113,.00089,.00052],material,0,3,start,p)
        if(pad)b.stalk([end,shift(end,n,-.0012)],[.00267,.0036],material,0,5,start,p)
      }
    }else{
      const path=[p],radii=[.00173]
      const len=kind==='petioles'?.044:.083
      for(let j=0;j<=12;j++){
        const f=j/12,a=f*turn*1.41
        path.push(shift(p,side,len*(1-.232*Math.cos(a))).addScaledVector(axis,len*(.32*Math.sin(a)-.26*f))
          .addScaledVector(n,.006+.016*f))
        radii.push(.0015-.00094*f)
      }
      b.stalk(path,radii,material,0,3,start,p)
    }
  }
}

const ivory=paint(0xfff6cf,0xffdb91,.747,3),cream=paint(0xfffdf1,0xf2e5ad,.71,3)
const blush=paint(0xe08465,0xe68c47,.612,3),anther=paint(0xf7ba36,0xc17d18,.49,3)
const berry=paint(0xdc7035,0xc92b28,.286,4),silk=paint(0xdac997,0xeee7d3,.68,4)
const stem=paint(0x688937,0x74512b,.247,2)

function petal(b,base,d,x,n,len,w,mat,head,steps,lift){
  const k=b.mark()
  for(let i=0;i<=steps;i++){
    const t=i/steps
    const center=shift(base,d,t*len).addScaledVector(n,lift*(t*t*.69+.31*t))
    const breadth=w*(i===steps?.229:.317+.683*Math.sin(t*Math.PI))
    for(const a of [-1,1]){
      const normal=n.clone().addScaledVector(x,.39*a).addScaledVector(d,-lift*t/len).normalize()
      b.point(shift(center,x,breadth*a),normal,mat,t,a,.76+.42*t,head.top,0,head.birth,head.top)
    }
    if(i)b.strip(k+i*2,2,0)
  }
}

function trumpet(b,head,d,level,i){
  const {size,top,site:{n}}=head
  const axis=d.clone().multiplyScalar(.69).addScaledVector(n,.833).normalize()
  const x=vec().crossVectors(n,d).normalize(),y=vec().crossVectors(axis,x)
  const base=shift(top,d,size*.011),lip=shift(base,axis,size*(.047+.01*Math.sin(i*3.47))).addScaledVector(d,.01)
  b.stalk([top,base,lip],[.0019,.0028,.0041],i%3?blush:ivory,0,level===2?5:3,head.birth,top)
  const count=level===2?5:3
  for(let j=0;j<count;j++){
    const a=turn*j/count,spread=around(a,x,y)
    const tangent=vec().crossVectors(axis,spread)
    petal(b,lip,spread,tangent,axis,size*(j===0?.025:.014),size*.0064,i%2?ivory:cream,head,level===2?3:2,.009)
  }
  if(level===2)for(let j=0;j<3;j++){
    const tip=shift(lip,axis,.024).addScaledVector(around(j*2.39,x,y),.006)
    b.stalk([lip,tip,shift(tip,axis,.003)],[.00046,.00087,.0012],anther,0,3,head.birth,top)
  }
}

function star(b,head,d,level,i){
  const {top,site:{n,u,v},size}=head
  const base=shift(top,d,.033*size).addScaledVector(n,.013*Math.sin(i*4.31))
  b.stalk([top,base],[.00132,.00102],ivory,0,3,head.birth,top)
  for(let j=0;j<4;j++){
    const axis=around(i*.716+j*turn/4,u,v)
    const x=vec().crossVectors(n,axis)
    petal(b,base,axis,x,n,.017*size,.0072*size,cream,head,level===2?3:2,.006)
  }
  b.stalk([base,shift(base,n,.007)],[.006,.002],anther,0,5,head.birth,top)
  if(level===2)for(let j=0;j<7;j++){
    const tip=shift(base,around(j*2.39,u,v),.008).addScaledVector(n,.013)
    b.stalk([base,tip],[.00078,.00052],ivory,0,3,head.birth,top)
  }
}

export function inflorescence(b,name,head,level){
  const {site:{p,u,v,n},top,size,spin,birth}=head
  const honey=name==='honeysuckle',count=level===2?7:level===1?5:4
  b.stalk([p,top],[.0023,.0013],stem,0,3,birth-.066,p)
  for(let i=0;i<count;i++){
    const d=around(spin+turn*i/count,u,v)
    if(level<1)petal(b,top,d,vec().crossVectors(n,d),n,.065*size,.016,ivory,head,level===0?2:1,.015)
    else if(honey)trumpet(b,head,d,level,i)
    else star(b,head,d,level,i)
    if(honey){
      const center=shift(top,d,.013*size).addScaledVector(n,.004+.005*(i%2))
      const r=level<1?.012:.009
      b.stalk([top,shift(center,n,-r),center,shift(center,n,r)],[.001,.002,r,.002],berry,0,level===2?6:3,birth,top)
    }
  }
  if(!honey){
    const plumes=level===2?29:level===1?18:6
    for(let i=0;i<plumes;i++){
      const d=around(i*2.399+spin,u,v),x=vec().crossVectors(n,d)
      const len=size*(.032+.026*Math.sin(i*7.33)**2)
      const curl=.018*Math.sin(i*3.68)
      const mid=shift(top,d,len*.59).addScaledVector(n,.014)
      const end=shift(top,d,len).addScaledVector(x,curl).addScaledVector(n,.025+.018*Math.sin(i*1.35))
      const k=b.mark()
      for(const [j,point] of [top,mid,end].entries()){
        const w=(level===2?.0021:level===1?.0037:.011)*(j===2?.19:1)
        for(const a of [-1,1])b.point(shift(point,x,w*a),n,silk,j*.5,a,.743+.26*j,top,0,birth,top)
        if(j)b.strip(k+j*2,2,0)
      }
    }
  }
}

// Clamped, opaque tissue. The red and green channels share one tile for
// palmate blades and narrow leaflets, respectively.
export function climberPixels(){
  const width=192,data=new Uint8Array(width*width*4)
  const sat=x=>Math.max(0,Math.min(1,x))
  const rib=(d,w)=>sat(1-Math.abs(d)/w)**2
  const dist=x=>x-Math.round(x)
  for(let j=0;j<width;j++)for(let i=0;i<width;i++){
    const u=(i+.5)/width-.5,v=(j+.5)/width,x=Math.abs(u),y=v*1.16-.16
    const a=Math.sin(37*u+51*v)*.54+.38*Math.cos(19*u-16*v)
    const b=Math.sin(179*u-29*v)*.52+.47*Math.cos(59*u+137*v)
    const edge=.0046*Math.sin(x*17+2.6*y)
    const r=Math.hypot(u,y),theta=Math.atan2(x,y)
    const fan=theta+.038*Math.sin(13*r+theta*1.4)
    const main=rib(u+.003*a,.017-.011*v)+.89*rib((fan-.826)*r,.015-.017*r)*sat(2.4-2.7*r)+
      .68*rib((fan-1.752)*r,.012-.024*r)*sat(1.71-r*4)
    const offset=Math.abs(dist(theta*1.195))
    const vein=dist(r*8.6-1.312*offset+.106*a+.056*b)
    const veinlets=rib(vein,.172)*sat(r*6.2)*sat(4.1-4.1*r)*sat(1.42-3.48*offset)
    const central=rib(x,.077-.041*v)
    const branches=rib(dist(6.39*v-2.131*x+.153*Math.sin(12*x)+edge),.18)*sat(3-5*x)
    const k=4*(i+j*width)
    data[k]=255*sat(main+.46*veinlets)
    data[k+1]=255*sat(central+.469*branches)
    data[k+2]=255*sat(.5+.32*a+.18*b)
    data[k+3]=255*sat(.5+.28*b+.224*Math.cos(89*x-200*y))
  }
  return {data,width,height:width}
}
