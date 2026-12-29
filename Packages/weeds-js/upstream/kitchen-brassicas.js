import {fruitHull} from './fruit-hull.js'
import {leafBlade,leafGrid,crownTier} from './kitchen-leaf.js'

const {sin,cos,PI:pi}=Math,turn=pi*2,golden=2.39996323

function greens(h,palette,type=h.leaf){
  return palette.map(c=>h.paint(c,c,.513,type))
}

// Each wrapper overlaps the previous one, with a bright turned lip.
// Its own seed controls the direction of the curl. A single cut at the
// base takes the whole whorl and leaves the outer skirt attached.
function wrappedHead(b,h,joint,phase,radius,red,compact){
  const palette=red?[0x503457,0x6f3b64,0x974867,0xb45674]:[0x4a793d,0x75a943,0xaac755,0xdcdc81]
  const hearts=greens(h,palette,h.grain)
  const height=radius*(red?2.151:1.946),clock=.167
  const center=joint.clone();center.y+=height*.52
  const profile=[[.031,.305],[.129,.609],[.262,.808],[.473,.941],[.677,.91],[.851,.721],[.952,.44]]
  fruitHull(b,h,joint,h.vec(0,1,0),height,(compact?profile.slice(1,6):profile).map(([t,w])=>[t,w*radius*(compact?1.071:1)]),
    compact?8:18,hearts[2],clock,phase,{refine:!compact,ribs:.021,lobes:3})
  const n=compact?3:10
  for(let i=0;i<n;i++){
    const u=compact?.121+.42*i:i/(n-1),a=phase+i*golden
    const tier=compact||i<3?0:i<6?1:2
    const steps=compact?4:tier===1?8:12,count=compact?5:tier===1?7:11
    const points=[]
    for(let j=0;j<=steps;j++){
      const progress=j/steps,t=progress*.245+.3775*(1-cos(pi*progress))
      const lift=sin(pi*t)**.381
      const angle=compact?-.591+(1.405+.771*u)*t:-1.19+(1.883+.792*u)*t
      const taper=Math.min(1,t*(compact?5.4:3.1))
      const radiusFactor=.804+taper*((compact?.442:.428)-u*(compact?.181:.204))
      for(let m=0;m<count;m++){
        const s=2*m/(count-1)-1,e=Math.abs(s)
        const az=a+((compact?.183:.078)+lift*1.13)*s+.679*t*t+.132*t
        const curl=.023*sin(t*14.1+3*s+a)+.02*sin(11*s+phase+i)
        const alpha=angle-(.017+lift*.273)*s*s+curl*(.26+.74*lift)
        const d=h.direction(az),face=d.clone().multiplyScalar(cos(alpha))
        face.y=sin(alpha)
        const rumple=red?.005:.024
        const crimp=rumple*cos(t*23-a+6*s)*sin(s*9.7-3*t)
        const lip=.067*(1-u)*t**5+.026*e**4*lift
        const pos=center.clone().addScaledVector(face,radius*(radiusFactor+lip+crimp+.015*(1-e)))
        pos.y=center.y+(pos.y-center.y)*height/(2*radius)
        face.addScaledVector(h.across(d),sin(t*12+a)*e*.134-4*crimp)
        face.y-=lip*2.7
        const light=.573+.377*t+.189*e+.117*t**4+crimp*2.6+.179*(1-e)**7
        points.push({pos,face:face.normalize(),t,s,light})
      }
    }
    leafGrid(b,hearts[Math.floor(u*3.052)],steps,count,points,joint,tier,clock,compact)
  }
}

function curd(b,h,joint,phase,r,compact){
  const colors=greens(h,[0xcac580,0xf4e7b6,0xfff3d9,0xf9edc3],h.grain)
  const up=h.vec(0,1,0),center=joint.clone().addScaledVector(up,r*.936)
  const clock=.162
  const profile=[[.051,.337],[.21,.673],[.409,.86],[.564,.93],[.691,.88],[.838,.65],[.947,.372]]
  fruitHull(b,h,joint,up,r*1.617,(compact?profile.filter((_,j)=>j%2):profile).map(([t,w])=>[t,r*w]),
    compact?8:16,colors[compact?2:1],clock,phase,{refine:!compact,lobes:7,ribs:.051})
  // Small rounded florets grow in clusters on the upper hemisphere. The
  // coarse curd remains under the gaps and carries the whole distance shot.
  const n=compact?9:29
  for(let i=0;i<n;i++){
    const a=phase+i*golden,d=h.direction(a)
    const y=1-(compact?1.034:1.339)*(i+.22)/n,normal=d.clone().multiplyScalar(Math.sqrt(1-y*y));normal.y=y
    const p=center.clone().addScaledVector(normal,r*(.833+.036*sin(a*3.1)))
    p.y=center.y+(p.y-center.y)*.71
    const size=r*((compact?.393:.278)+.041*sin(i*3.63+phase))
    const across=h.across(d),along=h.vec().crossVectors(normal,across)
    function tuft(c,w,tier,sides,material,origin){
      const top=c.clone().addScaledVector(normal,w*.914)
      const k=b.point(top,normal,material,1,0,1.076,joint,tier,clock,origin)
      for(let step=1;step<=2;step++){
        const t=step/2
        for(let j=0;j<sides;j++){
          const angle=a+j*turn/sides
          const edge=across.clone().multiplyScalar(cos(angle)).addScaledVector(along,sin(angle))
          const rim=c.clone().addScaledVector(edge,w*(1+.085*sin(5*angle))*sin(t*1.67))
            .addScaledVector(normal,w*(cos(1.67*t)-.108))
          const face=edge.clone().multiplyScalar(.837*t).addScaledVector(normal,1-.766*t).normalize()
          b.point(rim,face,material,1-t,cos(angle),1.127-.479*t*t,joint,tier,clock,origin)
          if(step>1){
            const v=k+1+j,z=k+1+(j+1)%sides
            b.triangle(v,z,v+sides,tier)
            b.triangle(z,z+sides,v+sides,tier)
          }
        }
      }
      b.fan(k,sides,tier)
    }
    const mat=colors[1+(i%3)]
    tuft(p,size,compact?0:i%2?1:0,compact?4:6,mat,joint)
    if(compact)continue
    for(let j=0;j<7;j++){
      const az=j*golden+i
      const offset=Math.sqrt(j/7)*.774
      const c=p.clone().addScaledVector(normal,(.606-.352*offset)*size)
        .addScaledVector(across,cos(az)*offset*size).addScaledVector(along,sin(az)*offset*size)
      tuft(c,size*(.454+.078*sin(az*3.17)),2,6,colors[1+(i+j)%3],c)
    }
  }
}

// The outside leaves follow successively smaller, steeper ellipses.
// Adjacent layers leave space for the centre and each other at the neck.
// The soft turn of the edge and the ruffled lip are measured in metres.
function skirt(b,h,root,phase,center,spread,end,width,mat,rank,tier,compact,savoy){
  const steps=compact?3:tier===1?8:savoy?16:12
  const cols=compact?3:tier===1?5:9
  const height=center-root.y
  const points=[]
  for(let j=0;j<=steps;j++){
    const u=j/steps,t=u*.187+.4065*(1-cos(pi*u))
    const lift=sin(t*pi)
    const theta=-pi*.5+.013+(pi*.5+end-.013)*t
    const vertical=sin(theta),lateral=cos(theta)
    const reach=spread*lateral
    const half=width*(.03+(1+.639*(t-.5))*lift**.476+(compact?.425*t**5:0))
    const aperture=Math.atan2(half,reach)
    for(let i=0;i<cols;i++){
      const s=i*2/(cols-1)-1,e=Math.abs(s)
      const a=phase+s*aperture*(1+.064*sin(17*t+phase+3*s))+.227*t*t*sin(phase*3)
      const d=h.direction(a)
      const wave=sin(21*t+4*s+phase)+.61*cos(34*t-7*s-phase)
      const crimp=savoy?.0081*sin(t*34+phase+5*s)*sin(s*8-2.8*t)*lift:0
      const rim=wave*e**3*(savoy?.0097:.0051)*lift
      const rib=half*.096*(1-e)**5
      const swell=(rim+crimp+rib)*t
      const flare=rank<.45?(1-rank/.45):0
      const spill=flare*t**3
      const bevel=compact?.031*t**5*e:0
      const r=reach+spill*.041-lateral*swell+bevel*vertical
      const y=center+vertical*height-.051*spill-vertical*swell+.016*lift*e**2+
        .021*t*lift*s*sin(phase*2.7)+rim*t-bevel*lateral
      const pos=d.clone().multiplyScalar(r);pos.y=y
      const face=d.clone().multiplyScalar(-height*lateral+.093*spill)
      face.y=-spread*vertical
      face.normalize().addScaledVector(h.across(d),s*(rim*17-.187)+crimp*21).normalize()
      const light=.626+.364*t+.175*e+.175*(1-e)**4+crimp*12+rim*7
      points.push({pos,face,t,s,light})
    }
  }
  leafGrid(b,mat,steps,cols,points,root,tier,.016+.228*rank,compact)
}

function headCrop(kind,b,h,rng,phase,variant,compact){
  const red=kind==='redCabbage',cauli=kind==='cauliflower'
  const savoy=kind==='savoy'
  const leaves=greens(h,red?[0x415e64,0x5d5573,0x825774]:cauli?[0x3d7061,0x4f896c,0x7d9e68,0xacc573]:
    [0x365f43,0x4f874c,0x759c45])
  const size=(.942+.078*rng())*(variant===1?.96:1.02)
  const base=h.vec(0,-.013,0),joint=h.vec(0,(cauli?.079:.056)*size,0)
  const petiole=h.paint(red?0x934368:0x82aa63,0xadac6a,.319)
  b.stalk([base,joint],[.031,.037],petiole,0,compact?4:8)
  const n=(cauli?15:13)+variant
  const center=joint.y+(cauli?.132:red?.134:.147)*size
  for(let i=0;i<n;i++){
    const rank=i/(n-1),a=phase+golden*i+.195*(rng()-.5)
    const u=.936+.13*rng(),v=rng()-.5
    const tier=crownTier(i,n)
    if(compact&&tier===2)continue
    const root=joint.clone().multiplyScalar(.38+.381*rank)
    const spread=(cauli?.174:red?.166:.196)+.159*(1-rank)
    const end=-.556+(cauli?1.516:1.086)*rank+.231*v
    const mat=leaves[Math.floor(rank*(cauli?3.21:2.706))]
    skirt(b,h,root,a,center,spread*size,end,(cauli?.103:.132)*size*u,mat,rank,tier,compact,savoy)
  }
  if(cauli)curd(b,h,joint,phase,.142*size,compact)
  else wrappedHead(b,h,joint,phase,(red?.121:.145)*size,red,compact)
}

function kohlrabi(b,h,rng,phase,variant,compact){
  const purple=variant===1
  const green=purple?[0x545e68,0x636781,0x7e6979]:[0x457569,0x578477,0x67965b]
  const skirt=greens(h,green),upper=greens(h,green,9)
  const tissue=h.paint(purple?0x70435e:0x83a44c,purple?0x8e406b:0xb3c36f,.227,h.grain)
  const rib=h.paint(purple?0xb67478:0xa7c37a,purple?0xa25867:0xb2c877,.306,h.grain)
  const scar=h.paint(purple?0xa06782:0x8eb768,purple?0xb35971:0x94b253,.228,h.grain)
  const base=h.vec(0,-.012,0),joint=h.vec(0,.026,0)
  b.stalk([base,joint],[.014,.024],h.paint(0x779546,0xa7a854,.276),0,compact?4:8)
  const clock=.112,height=.15+.016*rng(),r=height*.557
  const profile=[[.03,.41],[.12,.689],[.273,.941],[.48,1],[.734,.883],[.881,.706],[.943,.424]]
  fruitHull(b,h,joint,h.vec(0,1,0),height,(compact?profile.filter((_,j)=>j%2):profile).map(([t,w])=>[t,w*r]),compact?6:18,
    tissue,clock,phase,{refine:!compact,lobes:5,ribs:.043})
  for(let i=0;i<14+variant;i++){
    const a=phase+i*golden,d=h.direction(a)
    const low=i<3,rank=Math.max(0,(i-3)/(10+variant))
    const tier=low?0:crownTier(i-3,11+variant)
    if(compact&&tier===2)continue
    const side=rank*.84+.137
    const p=low?joint:h.step(joint,d,.876*r*Math.sqrt(1-(2*side-1)**2),height*side)
    const end=h.step(p,d,.077-.044*rank,low?.031:.039+.042*rank,.014*sin(3*a))
    const stem=low?skirt[1]:rib
    if(compact)b.thread(p,end,.014,a+pi*.5,stem,0,clock,.6,joint)
    else{
      const step=p.clone().lerp(end,.414)
      step.y+=.007
      b.stalk([p,step,end],[.007,.0058,.0039],stem,tier,4,clock,joint)
      if(!low){
        const axis=step.clone().sub(p).normalize()
        fruitHull(b,h,p,axis,.032,[[.19,.011],[.437,.012],[.734,.008]],
          6,scar,clock,phase+i,{joint,level:2,lobes:3,ribs:.131})
      }
    }
    leafBlade(b,h,end,a,low?skirt[0]:upper[i%3],{
      reach:.134-.057*rank,rise:low?-.009:.011+.137*rank,arch:.049,width:.061-.005*rank,
      tipCurl:rank*.059,bow:.023*sin(i*3.1),roll:.413*sin(a),cup:.166,ripple:.098,
      lobes:3,depth:.312,flare:.61,fullness:.57,level:tier,birth:clock,joint,compact,steps:16,cols:7,rounded:true
    })
  }
}

function sprouts(b,h,phase,compact,at){
  const green=greens(h,[0x81ab49,0x6d943b,0x99b651],h.grain)
  const n=32
  const scar=h.paint(0x739045,0x979e5c,.231)
  for(let i=0;i<n;i++){
    const a=phase+i*golden,d=h.direction(a),rank=i/(n-1)
    if(compact&&i%3===1)continue
    const base=at(.112+.651*rank)
    const axis=h.vec(d.x,.417+.241*rank,d.z).normalize()
    const r=(.024+.0037*cos(i*3.91+phase))*(1-.24*rank)
    const p=base.clone().addScaledVector(axis,.009)
    const clock=.14+.26*rank
    const mat=green[i%3]
    fruitHull(b,h,p,axis,r*2.171,compact?[[.55,r*1.17]]:[[.139,r*.613],[.49,r],[.805,r*.82]],
      compact?4:8,mat,clock,a,{refine:!compact})
    if(compact)continue
    // Each axillary bud is cupped by two leaves growing from its heel.
    const e=h.across(d),up=h.vec().crossVectors(e,axis)
    for(const side of [-1,1]){
      const across=e.clone().multiplyScalar(side)
      for(let j=0;j<=4;j++){
        const t=j*.25,open=sin(t*pi),theta=-1.24+t*2.334
        for(let k=0;k<4;k++){
          const s=k*2/3-1,spin=(.217+.968*open)*s+.45*t+i*.55
          const radial=across.clone().multiplyScalar(cos(spin)).addScaledVector(up,sin(spin)*side)
          const normal=axis.clone().multiplyScalar(sin(theta)).addScaledVector(radial,cos(theta))
          const q=p.clone().addScaledVector(axis,r*1.051).addScaledVector(normal,r*(1.136+.033*cos(a+5*t)))
          const id=b.point(q,normal,green[(i+1)%3],t,s,.742+.364*t+.117*Math.abs(s),p,2,clock,p)
          if(k===3&&j)b.strip(id-3,4,2)
        }
      }
    }
    const stub=h.step(base,d,.032,-.004)
    b.stalk([base,stub],[.006,.0044],scar,1,4,-.17)
  }
}

function stalked(kind,b,h,rng,phase,variant,compact){
  const kale=kind==='kale',purple=kale&&variant===2
  const colors=purple?[0x354352,0x594567,0x753960]:kale?[0x275947,0x3c7254,0x508550]:
    [0x457767,0x54825c,0x769665]
  const blades=greens(h,colors),tips=greens(h,colors,9)
  const stem=h.paint(purple?0x88405d:0x8ba955,0xab9d53,.33)
  const stalkHeight=kale?.387:.656
  const start=h.vec(0,-.008,0),top=h.step(start,h.direction(phase),.041,stalkHeight)
  const at=t=>start.clone().lerp(top,t)
  b.stalk([start,top],[.019,kale?.009:.016],stem,0,compact?5:9)
  if(!kale)sprouts(b,h,phase,compact,at)
  const n=(kale?21:17)+variant
  for(let i=0;i<n;i++){
    const rank=i/(n-1),a=phase+i*golden+.215*(rng()-.5),d=h.direction(a)
    const u=.928+.118*rng()
    const tier=crownTier(i,n)
    if(compact&&tier===2)continue
    const picked=kale&&rank>.28
    const base=at(kale?.192+.808*rank:.352+.648*(1-(1-rank)**1.39))
    const elbow=h.step(base,d,(kale?.061:.129)*(1-.677*rank),.033+.042*rank)
    const petiole=picked?h.paint(purple?0xad4f7c:0x77a468,purple?0x9d4071:0x94b95f,.393,h.grain):stem
    const clock=kale?.016+.176*rank:.115*rank
    if(compact)b.thread(base,elbow,.019,a+pi*.5,petiole,0,clock,.49)
    else b.stalk([base,elbow],[.0086,.0051],petiole,tier,4,clock)
    leafBlade(b,h,elbow,a,picked?tips[i%3]:blades[i%3],{
      reach:(kale?.279:.217)*(1-.703*rank**2)*u,rise:(kale?-.047:-.155)+(kale?.247:.309)*rank,
      arch:.079-.053*rank,width:(kale?.084:.103)*(1-.152*rank),cup:kale?.226:.149,
      roll:.49*sin(a*3.2),bow:.044*cos(a),ripple:kale?.312:.117,pucker:kale?.117:.036,
      lobes:kale?6:3,depth:kale?.372:.131,flare:kale?.14:.65,rounded:true,
      birth:clock,level:tier,joint:base,compact,steps:kale?18:12,cols:kale?7:5,frill:kale?.019:0
    })
  }
}

export function brassica(kind,b,rng,h,variant,compact){
  const phase=turn*rng()
  if(kind==='kohlrabi')kohlrabi(b,h,rng,phase,variant,compact)
  else if(kind==='kale'||kind==='brusselsSprouts')stalked(kind,b,h,rng,phase,variant,compact)
  else headCrop(kind,b,h,rng,phase,variant,compact)
}
