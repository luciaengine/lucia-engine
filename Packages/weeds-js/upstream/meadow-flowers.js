import {blade,tuft,planeFrame,berry} from './botany.js'

const pi=Math.PI,turn=pi*2,golden=2.39996323

export function meadowFlowerShape(kind,b,rng,h,variant=0){
  if(kind==='greatBurnet')return burnet(b,rng,h,variant)
  if(kind==='brownKnapweed')return knapweed(b,rng,h,variant)
  if(kind==='redClover')return clover(b,rng,h,variant)
  if(kind==='oxeyeDaisy')return daisy(b,rng,h,variant)
  if(kind==='grapeHyacinth')return hyacinth(b,rng,h,variant)
  if(kind==='dryStems')return straw(b,rng,h,variant)
  return spiny(b,rng,h,variant,kind==='teasel')
}

function burnet(b,rng,h,v){
  const {vec,paint,direction,step,leaf,flower,grain}=h
  const stem=paint(0x677340,0x896237,.43),rachis=paint(0x77412e,0x8c6134,.32)
  const foliage=[0x3f6938,0x5d7e48].map(c=>paint(c,0x937545,.76,leaf))
  const red=paint([0x801830,0x70182c,0x902038][v],0x592428,.54,flower)
  const velvet=paint(0xb53850,0x683129,.68,flower)
  const spent=paint(0x784034,0x71442b,.36,grain)
  const phase=.35+v*1.15,axis=direction(phase)
  const top=[.953,.918,.972][v]
  const path=[]
  for(let i=0;i<8;i++){
    const t=i/7
    path.push(step(vec(),axis,.067*t*t,top*t,.026*Math.sin(t*5)))
  }
  b.stalk(path,[.0056,.0051,.0046,.0042,.0038,.0032,.0027,.0019],stem,0,4)
  for(let i=0;i<6;i++){
    const start=b.mark(),a=phase+i*golden,d=direction(a)
    const p=i<3?path[0]:path[i-2]
    const len=.187-.018*i,tier=i===0||i===3?0:i%3===2?2:1
    const end=step(p,d,len,.095-.012*i)
    b.thread(p,end,.0039,a+pi*.5,stem,tier,-.2,.51)
    for(let j=0;j<4;j++){
      const origin=p.clone().lerp(end,.26+.175*j)
      for(const s of [-1,1]){
        blade(b,h,origin,a+s*(.98+.11*j),len*.315,.008,len*.207,foliage[j%2],tier,.014,a+j,.14,4)
      }
    }
    blade(b,h,end,a,len*.39,.006,len*.25,foliage[0],tier,.017,a,.18,4)
    b.attach(start,tier,p)
  }
  // The deep burgundy ellipses are solid at all distances. Short threads
  // on the sunny shoulder provide the close-range texture.
  for(let i=0;i<[4,5,3][v];i++){
    const start=b.mark(),a=phase+i*golden,tier=i<2?0:i===2?1:2
    const base=path[2+i]
    const p=i?step(base,direction(a),.124+.069*rng(),top-base.y-.065-.126*rng()):path[7]
    if(i){
      const elbow=base.clone().lerp(p,.64)
      elbow.y-=.036
      b.stalk([base,elbow,p],[.0035,.0026,.0019],rachis,tier,3)
    }
    const size=.0162+.0027*rng(),old=i===3
    berry(b,h,p,size,1.63,old?spent:red,tier,.21,p,9)
    for(let j=0;j<24;j++){
      const t=(j+.5)/24,theta=a+j*golden
      const d=direction(theta),rr=size*Math.sqrt(1-(2*t-1)**2)
      const q=step(p,d,.87*rr,(2*t-1)*size*1.63)
      const end=step(q,d,rr*.37,.003+.003*rng())
      b.thread(q,end,.0051,theta+pi*.5,old?spent:j%3?red:velvet,Math.max(tier,j%2?1:2),.21,.71,p)
      if(!old&&j%2)tuft(b,h,q,.0035,.0044,j%3?red:velvet,2,theta,4,.21)
    }
    b.attach(start,tier,base)
  }
}

function knapweed(b,rng,h,v){
  const {vec,paint,direction,step,leaf,flower,grain}=h
  const stem=paint(0x587044,0x9e7951,.42),green=paint(0x567442,0x9e7846,.77,leaf)
  const cup=paint(0x512d35,0x684128,.39,grain),ocher=paint(0x986346,0x96663a,.4,grain)
  const purple=paint([0x8e367f,0x702368,0x8c348e][v],0x773e57,.8,flower)
  const silk=paint([0xcc65bb,0xaf55b0,0xbe65bf][v],0xad6d87,.78,flower)
  const phase=.61+v*.93,axis=direction(phase),height=[.741,.69,.78][v]
  const root=vec(),branch=step(root,axis,.024,.319)
  const cross=step(root,axis,.016,.493),tip=step(root,axis,.058,height,.034)
  b.stalk([root,branch,cross,tip],[.0059,.0047,.0032,.0022],stem,0,4)
  for(let i=0;i<8;i++){
    const base=i<4?root.clone().lerp(branch,.19+.21*i):i<6?branch:cross
    const a=phase+i*golden
    const len=.186-.014*i
    blade(b,h,base,a,len,.012+.035*rng(),len*.274,green,i%2?1:0,.033+.028*rng(),a,.095,5)
  }
  const arms=[3,5,4][v]
  for(let i=0;i<arms;i++){
    const start=b.mark(),a=phase+i*golden,d=direction(a)
    const tier=i<2?0:i<4?1:2,base=i%2?branch:cross
    const old=i===arms-1
    const p=i?step(base,d,.127+.076*rng(),height-base.y-.042-.123*rng()):tip
    if(i){
      const bend=base.clone().lerp(p,.63)
      bend.y-=.027
      b.stalk([base,bend,p],[.0036,.0023,.0014],stem,tier,3)
      blade(b,h,bend,a,.081,.026,.023,green,Math.max(1,tier),.016,a,.075,4)
    }
    const r=(i?.021:.025)*(.93+.13*rng())
    berry(b,h,p,r,.92,cup,tier,.12,p,6)
    for(let j=0;j<13;j++){
      const theta=a+golden*j,ray=direction(theta)
      const q=step(p,ray,r*.75,(j%3-1)*r*.47)
      b.thread(q,step(q,ray,r*.34,r*.76),r*.45,theta+pi*.5,j%3?ocher:cup,Math.max(tier,1),.12,.17,p)
    }
    const bed=p.clone();bed.y+=r*.91
    if(old){
      tuft(b,h,bed,r*.87,r*.69,ocher,tier,a,7,.13)
    }else{
      // A dense, dark involucre under a bright, frayed crown.
      tuft(b,h,bed,r*1.32,r*.84,purple,tier,a,9,.21)
      for(let j=0;j<36;j++){
        const theta=a+golden*j,d=direction(theta),w=1-j/36
        const base=step(bed,d,r*w,r*.23)
        const elbow=step(base,d,r*w*.54,r*(.64+.37*rng()))
        const end=step(elbow,d,r*(.27+.25*w),r*.52)
        const detail=Math.max(tier,j%3===0?0:j%3===1?1:2)
        b.thread(base,elbow,.0078,theta+pi*.5,purple,detail,.21,.56,p)
        b.thread(elbow,end,.0054,theta+pi*.5,silk,detail,.21,.27,p)
        if(j%2===0)b.thread(elbow,step(end,d,.004,-.003,.005),.003,theta+pi*.5,silk,2,.21,.14,p)
      }
    }
    b.attach(start,tier,base)
  }
}

function clover(b,rng,h,v){
  const {vec,paint,direction,step,across,leaf,flower}=h
  const crown=paint(0x397332,0x927c45,.78,leaf),upper=paint(0x49833a,0x97783a,.78,9)
  const mark=[paint(0x99b765,0xb7a361,.73,leaf),paint(0xa6c36d,0xc0ad68,.72,9)]
  const stem=paint(0x688541,0x95844b,.42)
  const rose=paint([0xc24176,0xb94065,0xd6547a][v],0x925253,.75,flower)
  const pale=paint(0xf098a9,0xc59477,.74,flower)
  const root=vec(),up=vec(0,1,0),phase=v*.64+.37
  function trifoliate(base,a,persistent,level){
    const material=persistent?crown:upper
    const start=b.mark()
    const c=step(base,direction(a),persistent?.058:.052,persistent?.021+.008*rng():.049)
    b.thread(base,c,.0036,a+pi*.5,material,level,-.2,.56)
    for(let i=-1;i<=1;i++){
      const d=direction(a+i*1.93),side=across(d)
      const length=(persistent?.059:.048)*(i?.88:1),width=length*.37
      const dir=up.clone().addScaledVector(side,(rng()-.5)*.81).normalize()
      for(let j=0;j<=5;j++){
        const t=[0,.24,.49,.59,.79,1][j],w=[.06,.78,1,1,.84,.29][j]*width
        const stripe=j===3?mark[Number(!persistent)]:material
        const p=step(c,d,length*t,length*(.13*t+.128*Math.sin(pi*t)))
        let k
        for(const s of [-1,0,1]){
          const q=p.clone().addScaledVector(side,w*s)
          if(!s){q.y-=w*.14;if(j===2||j===3)q.addScaledVector(d,length*.104)}
          const normal=dir.clone().addScaledVector(side,-s*.36).addScaledVector(d,.4*t).normalize()
          const id=b.point(q,normal,stripe,t,s,.83+.14*t,c,level,-.2)
          if(s===-1)k=id
        }
        if(j)b.strip(k,3,level)
      }
    }
    b.attach(start,level,base)
  }
  for(let i=0;i<5;i++)trifoliate(root,phase+i*golden,true,i<2?0:i<4?1:2)
  for(let i=0;i<[3,4,3][v];i++){
    const start=b.mark(),a=phase+i*golden,d=direction(a)
    const tier=i<2?0:i===2?1:2
    const knee=step(root,d,.041+.023*rng(),.09),base=step(root,d,.056+.036*rng(),.184)
    const tip=step(root,d,.046+.05*rng(),.325-i*.028+.012*rng(),.027*Math.cos(a))
    b.stalk([root,knee,base,tip],[.0036,.0032,.0027,.0017],stem,tier,3)
    trifoliate(knee,a+.67,false,Math.max(1,tier))
    trifoliate(base,a-.82,false,tier)
    const r=.024+.003*rng()
    berry(b,h,tip,r,1.12,rose,tier,.28,tip,7)
    for(let j=0;j<39;j++){
      const theta=a+golden*j,z=(j+.5)/24-.71,w=Math.sqrt(1-z*z),side=direction(theta)
      const origin=step(tip,side,w*r*.75,z*r)
      const end=step(tip,side,w*r*1.24,z*r*1.13+.007)
      const detail=Math.max(tier,j%4===0?0:j%2?1:2)
      b.thread(origin,end,.0082,theta+pi*.5,j%3?rose:pale,detail,.28,.7,tip)
      if(j%3===0)tuft(b,h,end,.0047,.006,pale,Math.max(1,detail),theta,4,.28)
    }
    b.attach(start,tier,root)
  }
}

function daisy(b,rng,h,v){
  const {vec,paint,direction,step,leaf,flower}=h
  const stem=paint(0x66823e,0x947443,.41),green=paint(0x5a8036,0xa18648,.76,leaf)
  const white=paint(0xfffcf0,0xe7d2ae,.8,flower),cream=paint(0xfaf2d6,0xe1bb83,.79,flower)
  const honey=paint(0xf1ad1d,0x8d571e,.6,flower),sun=paint(0xffcd39,0x96602a,.62,flower)
  const root=vec(),phase=.24+v*.63
  for(let i=0;i<7;i++){
    const a=phase+i*golden
    blade(b,h,root,a,.106+.07*rng(),.028+.045*rng(),.033+.01*rng(),green,i===0?0:i<4?1:2,.051,a,.21,7)
  }
  for(let i=0;i<[3,2,4][v];i++){
    const start=b.mark(),a=phase+i*golden,d=direction(a),tier=i===0?0:i===1?1:2
    const hgt=i===0?.655:.438+.162*rng(),len=i===0?.042:.112+.07*rng()
    const mid=step(root,d,len*.53,hgt*.36),knee=step(root,d,len*.73,hgt*.66,.028)
    const center=step(root,d,len,hgt)
    b.stalk([root,mid,knee,center],[.0042,.0033,.0023,.0019],stem,tier,3)
    blade(b,h,mid,a,.118,.043,.027,green,Math.max(1,tier),.028,a,.123,6)
    blade(b,h,knee,a-pi*.8,.057,.044,.014,green,Math.max(1,tier),.021,a,.13,4)
    const n=d.clone().multiplyScalar(i?.56:.41).addScaledVector(vec(0,1,0),1).normalize()
    const {ray}=planeFrame(h,n)
    const radius=(i?.045:.054)*(.92+.14*rng())
    for(let j=0;j<17;j++){
      const angle=turn*j/17+a,petal=ray(angle),side=ray(angle+pi*.5),mat=j%3?white:cream
      const length=radius*(.941+.104*rng()),lift=(rng()-.48)*.24
      const k=b.point(center,n,mat,0,0,.81,center,tier,.21)
      for(const [t,w] of [[.49,-.16],[.94,-.125],[1.025,.04],[.87,.154],[.49,.16]]){
        const p=center.clone().addScaledVector(petal,t*length).addScaledVector(side,w*length)
          .addScaledVector(n,length*(.089*Math.sin(t*pi)+lift*t))
        const normal=n.clone().addScaledVector(petal,t*.22-lift).addScaledVector(side,w).normalize()
        b.point(p,normal,mat,t,w*6,.83+.23*t,center,tier,.21)
      }
      for(let j=1;j<5;j++)b.triangle(k,k+j,k+j+1,tier)
    }
    const p=center.clone().addScaledVector(n,.005)
    tuft(b,h,p,radius*.365,.013,honey,tier,a,10,.21)
    for(let j=0;j<17;j++){
      const q=p.clone().addScaledVector(ray(j*golden),radius*.31*Math.sqrt(j/17)).addScaledVector(n,.011-.00024*j)
      tuft(b,h,q,.0039,.0034,j%3?sun:honey,Math.max(tier,j%2?1:2),j,4,.21)
    }
    b.attach(start,tier,root)
  }
}

function hyacinth(b,rng,h,v){
  const {vec,paint,direction,step,leaf,flower}=h
  const leaves=[0x3e713e,0x569749,0x678e43].map(c=>paint(c,0xa69954,.77,leaf))
  const stem=paint(0x709451,0x967649,.42)
  const blue=paint([0x263eae,0x413da5,0x354dbb][v],0x604e79,.71,flower)
  const sky=paint(0x7087e7,0x9887b2,.76,flower),rim=paint(0xb9cafa,0xb7abb2,.8,flower)
  const phase=v*.47+.2,root=vec()
  for(let i=0;i<9;i++){
    const a=phase+i*golden
    const base=step(root,direction(a),.007,-.002)
    const outer=i%3===0
    blade(b,h,base,a,outer?.153:.059+.054*rng(),outer?.012+.014*rng():.049+.04*rng(),
      .012+.005*rng(),leaves[i%3],i<3?0:i<6?1:2,.051+.032*rng(),a,0,i<3?5:7)
  }
  for(let i=0;i<[3,4,2][v];i++){
    const start=b.mark(),a=phase+golden*i,d=direction(a),tier=i===0?0:i===1?1:2
    const tip=step(root,d,i?.038+.019*rng():.015,(i?.113+.044*rng():.181))
    const knee=tip.clone().multiplyScalar(.61)
    knee.x*=1.24;knee.z*=1.24
    b.stalk([root,knee,tip],[.0029,.0021,.0013],stem,tier,3)
    const p=knee.clone().lerp(tip,.22)
    b.stalk([p,p.clone().lerp(tip,.65),tip],[.0064,.0051,.0029],blue,tier,5,.24,p)
    for(let j=0;j<21;j++){
      const t=(j+.21)/21,angle=a+j*golden
      const axis=direction(angle),q=p.clone().lerp(tip,t),r=.0058*(1-.45*t*t)
      const center=step(q,axis,r*1.12,-.002)
      const pigment=t>.79?sky:blue
      const detail=Math.max(tier,j%2?1:0)
      berry(b,h,center,r,1.31,pigment,detail,.24,center,5)
      if(j%2===0&&t<.77){
        const edge=step(center,axis,r*.34,-r*.96)
        tuft(b,h,edge,r*.49,r*.24,rim,2,angle,4,.24)
      }
    }
    tuft(b,h,tip,.0047,.0068,sky,tier,phase,6,.24)
    b.attach(start,tier,root)
  }
}

function spiny(b,rng,h,v,teasel){
  const {vec,paint,direction,step,leaf,grain,flower}=h
  const stem=paint(teasel?0x83683e:0x718144,0x88643d,.36)
  const pale=paint(0xbb9a5d,0xc0a46e,.43,grain)
  const dark=paint(0x715031,0x684329,.33,grain)
  const buff=paint(teasel?0x966737:0x85633b,0x9c7044,.48,grain)
  const foliage=paint(teasel?0x908051:0x627445,0xa58751,.68,leaf)
  const violet=paint(0x9b487a,0x845d63,.75,flower)
  const phase=v*.54+.24,axis=direction(phase),root=vec()
  const height=(teasel?1.39:.986)*[1,.9,.964][v]
  const path=[]
  for(let j=0;j<6;j++){
    const t=j/5
    path.push(step(root,axis,.073*t*t,t*height,.028*Math.sin(5.3*t)))
  }
  b.stalk(path,[.008,.007,.0065,.005,.0046,.0032],stem,0,4)
  for(let j=0;j<4;j++){
    const a=phase+j*1.66
    for(const side of [-1,1]){
      const angle=a+side*pi*.5,p=path[j]
      const len=(teasel?.248:.196)-.029*j
      const tier=j===1?0:j===3?2:1
      blade(b,h,p,angle,len,j?.027:.04,len*(teasel?.25:.41),foliage,tier,.055,angle,teasel?.086:.42,8)
      if(!teasel)for(let k=0;k<4;k++){
        const d=direction(angle+(k-1.6)*.52)
        blade(b,h,p,Math.atan2(d.z,d.x),len*.74,.043,len*.121,foliage,2,.014,k,.44,5)
      }
    }
  }
  for(let i=0;i<[3,4,2][v];i++){
    const start=b.mark(),a=phase+i*golden,d=direction(a)
    const tier=i<2?0:i===2?1:2,base=path[i%2?3:2]
    const p=i?step(base,d,.126+.114*rng(),height-base.y-.156-.191*rng()):path[5]
    if(i){
      const elbow=base.clone().lerp(p,.56)
      elbow.y-=.036
      b.stalk([base,elbow,p],[.004,.003,.0019],stem,tier,3)
    }
    const r=(teasel?.027:.029)*(i?.84:1)
    const ratio=teasel?1.91:1.04
    berry(b,h,p,r,ratio,dark,tier,.052,p,9)
    for(let j=0;j<11;j++){
      const theta=a+turn*j/11,ray=direction(theta)
      const q=step(p,ray,.35*r,-r*ratio*.83),reach=j%2?1.86:1.36
      const tip=step(p,ray,r*reach,teasel?(.012+.063*rng()):r*.49)
      b.thread(q,tip,.0076,theta+pi*.5,buff,tier,.05,.056,p)
    }
    for(let j=0;j<63;j++){
      const t=(j+.5)/63,z=2*t-1,w=Math.sqrt(1-z*z),angle=a+golden*j,ray=direction(angle)
      const start=step(p,ray,r*w*.77,z*ratio*r*.96)
      const tip=step(p,ray,r*w*(1.12+.22*rng()),z*ratio*r+.008)
      const level=Math.max(tier,j%5===0?0:j%2?1:2)
      b.thread(start,tip,.009,angle+pi*.5,j%4?buff:pale,level,.052,.17,p)
    }
    if(!teasel){
      const c=p.clone();c.y+=r*.86
      berry(b,h,c,r*.71,.92,pale,tier,.12,c,7)
      for(let j=0;j<32;j++){
        const theta=golden*j,ray=direction(theta)
        const q=step(c,ray,r*(.4+.68*rng()),r*(.74+.68*rng()))
        b.thread(c,q,.0049,theta+pi*.5,j%4?violet:pale,Math.max(tier,j%3?1:0),.24,.32,p)
      }
    }
    b.attach(start,tier,base)
  }
}

function straw(b,rng,h,v){
  const {vec,direction,step,paint,grain,leaf}=h
  const shades=[0xa2824a,0xbf995e,0x8c6b46].map(c=>paint(c,c,.4))
  const grainMat=paint(0xb78d57,0xb9975a,.58,grain),flag=paint(0xb8a066,0xc0a573,.67,leaf)
  const root=vec(),phase=.47*v
  for(let i=0;i<12;i++){
    const a=phase+i*golden,d=direction(a),tier=i<4?0:i<9?1:2
    const start=b.mark(),len=i===0?.73:.175+.49*rng(),span=.043+.129*rng()
    const base=step(root,d,.017,0),knee=step(base,d,span*.42,len*(.51+.16*rng()))
    const broken=i%3===1
    const tip=step(knee,d,broken?.093:span*.36,broken?len*.038:len-knee.y,.06*(rng()-.5))
    b.stalk([base,knee,tip],[.0031,.0024,broken?.0017:.00086],shades[i%3],tier,3)
    const point=base.clone().lerp(knee,.76)
    blade(b,h,point,a+1.24,.122,.009-.066*rng(),.012,flag,tier,.03,a,0,4)
    if(i===v||i===6){
      const end=step(tip,d,.013,.046)
      b.stalk([tip,tip.clone().lerp(end,.58),end],[.0024,.006,.0016],grainMat,tier,4,.12,tip)
      for(let j=0;j<7;j++){
        const p=tip.clone().lerp(end,j/7),theta=a+j*golden
        b.thread(p,step(p,direction(theta),.009,.027),.0025,theta+pi*.5,grainMat,Math.max(tier,1),.14,.14,tip)
      }
    }
    b.attach(start,tier,base)
  }
}
