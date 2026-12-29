import {namedProfiles} from './taxonomy.js'
// Cover crops, dye plants, traditional field crops and two cereal companions.
import {floweringCrop,leaflet,stemPoint,filament,spindle} from './pulses.js'

export const industrialProfiles=namedProfiles({
  tobacco:floweringCrop('Tobacco',1.72,.754,.407,.224,.19,3.54,8.85,0x69903a,0xc8893f,0xf5a697,.182,.71,.512),
  hemp:floweringCrop('Fibre hemp',2.12,.399,.241,.093,.281,2.54,6.22,0x487833,0x989143,0xadc26c,.519,.374,.238),
  mustard:floweringCrop('White mustard',.938,.259,.168,.064,.343,2.14,4.87,0x608530,0xb18a3d,0xffdf26,.641,.28),
  phacelia:floweringCrop('Phacelia',.728,.248,.148,.05,.402,1.93,4.54,0x527f46,0xa37e4b,0x9a83ff,.692,.263),
  oilRadish:floweringCrop('Oil radish',1.069,.291,.179,.063,.323,2.43,5.26,0x557c31,0xb08b46,0xede0ff,.635,.301),
  woad:floweringCrop('Woad',1.129,.347,.204,.077,.376,2.28,5.39,0x4c8059,0x977342,0xffdb29,.577,.336,.28,false),
  madder:floweringCrop('Madder',.612,.361,.215,.076,.287,1.76,4.24,0x407735,0x95613e,0xd1d848,.526,.379,.28,false),
  weld:floweringCrop('Weld',1.292,.325,.197,.062,.386,2.39,5.72,0x618b31,0xc48e45,0xf1ed8e,.615,.351,.28,false),
  fullersTeasel:floweringCrop("Fuller's teasel",1.56,.488,.307,.136,.292,2.85,6.42,0x4c7849,0x9d6943,0xce97ec,.427,.43,.28,false),
  jerusalemArtichoke:floweringCrop('Jerusalem artichoke',2.176,.692,.342,.21,.274,3.51,8.25,0x537734,0xbb853e,0xffc222,.269,.593,.35,false),
  corncockle:floweringCrop('Corncockle',.896,.287,.182,.051,.435,2.18,5.01,0x749567,0x9d8b63,0xe349a1,.674,.328,.193),
  charlock:floweringCrop('Charlock',.729,.304,.188,.065,.37,1.973,4.78,0x618634,0xb98c46,0xfcbe16,.563,.326)
})

const pi=Math.PI,turn=pi*2,golden=2.39996323
const colors={
  // Soft petal and throat, then fresh and dry fruit.
  tobacco:[0xffdfcc,0xffeda5,0x739336,0x814224],
  hemp:[0xd0d47a,0xf9df9c,0x72933d,0x918350],
  mustard:[0xfff884,0xfdae19,0x95ac41,0xa07335],
  phacelia:[0xc3bbff,0xf1eaff,0x82a34b,0x955523],
  oilRadish:[0xc485d5,0xffcd28,0x7b9633,0x9c6632],
  woad:[0xffec49,0xeb9121,0x6d8155,0x352535],
  madder:[0xeaf090,0xe0b34e,0xb12636,0x231e36],
  weld:[0xfff1b1,0xd5cf33,0x82933e,0xa87936],
  fullersTeasel:[0xfce6f8,0xd8ccec,0xa18b46,0x815130],
  jerusalemArtichoke:[0xffe041,0xbe591b,0x92632b,0x5c3726],
  corncockle:[0xfb8dbe,0xffefd7,0x758843,0x805733],
  charlock:[0xffe74b,0xea7614,0x8bad39,0x8f6426]
}

function palette(h,kind,variant){
  const {paint}=h,{green,gold,bloomColor}=industrialProfiles[kind]
  const [flare,throat,young,ripe]=colors[kind]
  const tone=kind==='oilRadish'&&variant===1?0xfff3ec:bloomColor
  const stem=kind==='madder'?0x835346:kind==='fullersTeasel'?0x65703c:green
  return {
    stalk:paint(stem,gold,.34),
    leaf:paint(green,gold,.78,1),
    bud:paint(young,gold,.53),
    flower:paint(tone,0xb78d64,.89,3),
    bell:kind==='phacelia'||kind==='tobacco',
    cleft:kind==='corncockle',
    anther:kind==='phacelia'?paint(0x5948b3,0x80648a,.58,3):null,
    rim:paint(flare,0xbc8e5c,.92,3),
    center:paint(throat,0xbe7e37,.58,3),
    fruit:paint(young,ripe,.36,4)
  }
}

// Keep the crease of an arching blade illuminated, even as the margin
// twists away. A rhythm of paired incisions makes the lower brassica leaves.
function blade(b,h,p,a,span,rise,width,m,level,birth,{cut=0,ripple=.058,arch=.23,full=.43}={}){
  const d=h.direction(a),edge=h.across(d),phase=a*1.73
  const broad=width>.086
  const count=level===0?broad?4:3:level===1?broad?6:4:broad?10:6
  const curl=.33*Math.sin(phase),roll=.19*Math.cos(a*1.3)
  let prev
  for(let i=0;i<=count;i++){
    const u=i/count,t=u+4*u*(1-u)*(full-.5),lift=Math.sin(pi*t)
    const widthAt=width*.5*Math.sin(pi*u)**.694*(1-(i%2?0:cut*(1-u)))
    const center=h.step(p,d,span*(.61+t*.39)*t,rise*t+span*arch*lift,span*.061*t*t*Math.sin(phase))
    const slope=(rise/span+arch*pi*Math.cos(pi*t))/(.61+.78*t)
    const up=h.vec(-slope*d.x,1,-slope*d.z).normalize()
    const bank=roll+curl*t
    const side=edge.clone().multiplyScalar(Math.cos(bank)).addScaledVector(up,Math.sin(bank))
    up.multiplyScalar(Math.cos(bank)).addScaledVector(edge,-Math.sin(bank))
    const shade=.721+.35*t
    if(i===0||i===count){
      const k=b.point(center,up,m,t,0,shade,p,level,birth)
      if(i){
        b.triangle(prev,k,prev+1,level)
        b.triangle(prev+1,k,prev+2,level)
      }
      prev=k
      continue
    }
    let start
    for(let s=-1;s<=1;s++){
      const wave=ripple*Math.sin(5.1*t+phase+8*t+s)
      const fold=(.177+wave)*Math.abs(s)
      const q=center.clone().addScaledVector(side,widthAt*s*(1+wave)).addScaledVector(up,-widthAt*fold)
      const n=up.clone().addScaledVector(side,(.29+wave)*s).normalize()
      const k=b.point(q,n,m,t,s,shade*(s?.937:1.168),p,level,birth)
      if(s===-1)start=k
    }
    if(i===1){
      b.triangle(prev,start,start+1,level)
      b.triangle(prev,start+1,start+2,level)
    }else b.strip(start,3,level)
    prev=start
  }
}

// A lobed rim and an open throat share one receptacle. A tube can put
// that rim ahead of the hinge, so the flower closes all the way to its stem.
function corolla(b,h,p,a,tilt,r,m,level,birth,petals,neck=0,ray=false,joint=p){
  const n=h.direction(a).multiplyScalar(Math.sin(tilt))
  n.y=Math.cos(tilt)
  const u=h.across(h.direction(a)),v=h.vec().crossVectors(n,u)
  const end=p.clone().addScaledVector(n,neck)
  if(neck){
    b.stalk([p,end],[r*.185,r*.31],m.flower,level,level?4:3,birth,p)
  }
  const center=b.point(end,n,m.center,.03,0,.79,joint,level,birth)
  const detail=level===2
  const contour=ray?[.26,.91,1,.86]:
    m.bell?detail?[.667,.92,1,.953]:[.675,1,.957]:
    m.cleft&&detail?[.48,.93,1,.85,.987,.898]:
    detail?[.369,.875,1,.866]:[.412,1,.926]
  const count=petals*contour.length
  for(let i=0;i<count;i++){
    const t=i%contour.length
    const theta=a+turn*i/count
    const d=u.clone().multiplyScalar(Math.cos(theta)).addScaledVector(v,Math.sin(theta))
    const scale=contour[t]*(1+.048*Math.cos(theta*3.1))
    const arch=ray?.128*Math.sin(6*theta+.9)-.069:(m.bell?.535:.241)+.084*Math.sin(theta*3)
    const q=end.clone().addScaledVector(d,r*scale).addScaledVector(n,r*scale*arch)
    const face=n.clone().addScaledVector(d,-1.23*arch).normalize()
    const mat=t===0||detail&&t===3?m.rim:m.flower
    b.point(q,face,mat,scale,Math.sin(theta*petals),.836+.26*scale,joint,level,birth)
  }
  b.fan(center,count,level)
  if(ray||detail&&r>=.023){
    const axis=end.clone().addScaledVector(n,r*(ray?.28:.207))
    spindle(b,h,end,axis,r*(ray?.39:.213),m.center,level,birth,
      {sides:ray?9:5,depth:1,joint})
  }
}

function fruit(b,h,p,angle,reach,radius,m,level,flat=false){
  const tip=h.step(p,h.direction(angle),.57*reach,.793*reach)
  spindle(b,h,p,tip,radius,m.fruit,level,.514,
    {sides:level===2&&radius>.009?4:3,rings:level===2&&!flat?2:1,depth:flat?.267:.83,
      phase:angle,bend:reach*.088,taper:flat?-.97:.39,beads:.116})
}

// A loose bouquet of bilateral branches. The main and secondary flower
// clusters remain at their planted sites throughout the distance fades.
function bouquet(b,h,kind,p,a,size,m,tier){
  const tobacco=kind==='tobacco',woad=kind==='woad',madder=kind==='madder'
  const radish=kind==='oilRadish',wild=kind==='charlock'
  const r=(tobacco?.028:woad?.018:madder?.012:radish?.027:wild?.021:.02)*size
  const total=tobacco?4:woad?7:madder?5:6
  for(let i=0;i<total;i++){
    const angle=a+i*golden
    const d=h.direction(angle)
    const spread=(i===0?0:1.27+.32*(i%3))*r*(tobacco?1.83:woad?1.34:1)
    const level=Math.max(tier,i===0||!tobacco&&!madder&&i===1?0:i<3?1:2)
    const node=h.step(p,d,spread,(i===0?1.74:.83+.96*Math.sin(i*1.8))*r)
    const mark=b.mark()
    filament(b,p,node,.0032*size,m.stalk,level)
    const tilt=(tobacco?1.284:madder?.83:.594)+.391*Math.cos(angle)
    corolla(b,h,node,angle,tilt,r,m,level,.405+.016*i,tobacco||madder?5:4,tobacco?2.36*r:0)
    if(madder){
      const tip=h.step(node,d,.0026,-.015)
      spindle(b,h,node,tip,.0083,m.fruit,level,.53,{sides:level?5:3,depth:1})
    }else if(woad)fruit(b,h,node,angle,-.024*size,.0086*size,m,level,true)
    else if(tobacco)fruit(b,h,node,angle,.029*size,.013*size,m,level)
    else fruit(b,h,node,angle,(radish?.074:.052)*size,(radish?.0078:.0046)*size,m,level)
    b.attach(mark,level,p)
  }
}

function daisy(b,h,p,a,size,m,tier){
  const normal=h.direction(a)
  normal.y=.41
  const r=.091*size
  const base=p.clone().addScaledVector(normal,-r*.41)
  const mark=b.mark()
  spindle(b,h,base,p,r*.51,m.bud,tier,-.2,{sides:6,depth:1,joint:p})
  corolla(b,h,p,a,1.18,r,m,tier,.416,10,0,true)
  const axis=p.clone().addScaledVector(normal,r*.267)
  spindle(b,h,base,axis,r*.463,m.fruit,tier,.544,{sides:6,depth:1,joint:p})
  if(tier===2){
    const side=h.across(normal),up=h.vec().crossVectors(normal,side).normalize()
    for(let i=0;i<13;i++){
      const theta=i*golden
      const point=base.clone().addScaledVector(side,r*.39*Math.cos(theta)).addScaledVector(up,r*.39*Math.sin(theta))
      const bract=point.clone().addScaledVector(normal,r*.31).lerp(base,-.42)
      filament(b,point,bract,r*.163, m.bud,tier)
    }
  }
  b.attach(mark,tier,p)
}

function corncockle(b,h,p,a,size,m,tier){
  const d=h.direction(a),r=.038*size
  const center=h.step(p,d,.68*r,.86*r)
  const mark=b.mark()
  spindle(b,h,p,center,r*.37,m.bud,tier,-.2,{sides:5,depth:1})
  // The five long pointed sepals extend past the edge of the pink corolla.
  for(let i=0;i<5;i++){
    const angle=a+i*turn/5,side=h.direction(angle)
    const end=h.step(center,side,r*1.238,r*.23-r*.54*Math.cos(angle-a))
    filament(b,p,end,r*.201,m.bud,tier,-.2,.063)
  }
  corolla(b,h,center,a,.565,r,m,tier,.37,5)
  fruit(b,h,center,a,.023*size,.012*size,m,tier)
  b.attach(mark,tier,p)
}

function scorpion(b,h,p,a,size,m,tier){
  // The rachis bends back on itself. Cup size diminishes along the curl,
  // ending in a pair of small closed buds rather than a straight spike.
  const d=h.direction(a)
  const mark=b.mark()
  let prev=p
  for(let i=0;i<7;i++){
    const t=i/6,r=size*(.026-.015*t)
    const theta=t*4.48
    const point=h.step(p,d,.054*size*Math.sin(theta),.043*size*(1-Math.cos(theta)),.014*size*t)
    if(i)filament(b,prev,point,.0038*size,m.stalk,tier)
    const level=Math.max(tier,i===1?0:i%3===0?1:2)
    const az=a+(i%2?.978:-.928)
    const tilt=.739+.63*Math.sin(theta+.87)
    if(i<6){
      corolla(b,h,point,az,tilt,r,m,level,.413+.024*i,5)
      fruit(b,h,point,az,r*.724,r*.381,m,level)
      const axis=h.direction(az).multiplyScalar(Math.sin(tilt))
      axis.y=Math.cos(tilt)
      const side=h.across(h.direction(az))
      const across=h.vec().crossVectors(axis,side)
      for(let j=0;j<5;j++){
        const phi=az+turn*j/5
        const tip=point.clone().addScaledVector(axis,r*(1.31+.179*Math.sin(phi)))
          .addScaledVector(side,r*.521*Math.cos(phi)).addScaledVector(across,r*.526*Math.sin(phi))
        const birth=.413+.024*i
        filament(b,point,tip,r*.068,m.rim,2,birth,.678)
        const cap=tip.clone().addScaledVector(axis,r*.197)
        filament(b,tip,cap,r*.127,m.anther,2,birth,.783,point)
      }
    }else{
      const tip=h.step(point,d,.011*size,.004)
      spindle(b,h,point,tip,r,m.bud,2,-.2,{sides:3})
    }
    prev=point
  }
  b.attach(mark,tier,p)
}

// The receptacle persists through flowering. The bases of the scales and
// florets sit inside its curved wall, even when a host only shows bare seed.
function teaselHead(b,h,p,a,length,m,tier){
  const d=h.direction(a)
  const axis=d.clone().multiplyScalar(.128)
  axis.y=1
  axis.normalize()
  const side=h.across(d),forward=h.vec().crossVectors(axis,side)
  const ray=theta=>forward.clone().multiplyScalar(Math.cos(theta)).addScaledVector(side,Math.sin(theta))
  const radius=length*(.267+.019*Math.cos(a*2.37))
  const at=t=>p.clone().addScaledVector(axis,length*t)
  const width=t=>radius*Math.pow(Math.sin(pi*t),.423)*(1.08-.182*t)
  const thorn=h.paint(0xb7bf70,0xd1a66e,.61)
  const dark=h.paint(0x6a7645,0x754936,.449)
  const mark=b.mark()
  const sides=tier?7:8
  const root=b.point(p,axis.clone().negate(),dark,0,0,.49,p,tier,-.2)
  const end=b.point(at(1),axis,thorn,1,0,.882,p,tier,-.2)
  let prev
  for(const t of [.093,.329,.636,.886]){
    const point=at(t)
    let rim
    for(let j=0;j<sides;j++){
      const outward=ray(a+turn*j/sides)
      const v=point.clone().addScaledVector(outward,width(t))
      const face=outward.clone().addScaledVector(axis,Math.pow(t-.5,3)*16).normalize()
      const k=b.point(v,face,dark,t,j%2,.738+.241*t+.083*Math.sin(5.47*j+t),p,tier,-.2)
      if(!j)rim=k
    }
    for(let j=0;j<sides;j++){
      const u=rim+j,v=rim+(j+1)%sides
      if(prev===undefined)b.triangle(root,u,v,tier)
      else{
        b.triangle(u-sides,u,v-sides,tier)
        b.triangle(v-sides,u,v,tier)
      }
      if(t===.886)b.triangle(end,v,u,tier)
    }
    prev=rim
  }
  const scales=tier?73:169
  for(let i=0;i<scales;i++){
    const t=(i+.65)/scales,angle=a+i*golden
    const out=ray(angle),edge=h.vec().crossVectors(axis,out)
    const shaft=at(t),w=width(t)
    const seat=shaft.clone().addScaledVector(out,w*.829)
    const point=shaft.addScaledVector(out,w+radius*(.227+.098*Math.sin(angle)))
      .addScaledVector(axis,radius*(.071+.336*t))
    const level=Math.max(tier,i%12?2:1)
    const mat=i%5?thorn:m.fruit
    const birth=i%5?-.2:.47
    const n=out.clone().addScaledVector(axis,.48).normalize()
    const tooth=radius*(.074+.028*Math.cos(i))
    const k=b.point(seat.clone().addScaledVector(edge,-tooth),n,mat,0,-1,.49,seat,level,birth)
    b.point(seat.clone().addScaledVector(edge,tooth),n,mat,0,1,.65,seat,level,birth)
    b.point(point,n,mat,1,0,1.328,seat,level,birth)
    b.triangle(k,k+1,k+2,level)
    if(level===2&&i%5===1){
      const hook=point.clone().addScaledVector(axis,-radius*.068).addScaledVector(out,radius*.047)
      b.point(hook,n,mat,1,.08,1.16,seat,level,birth)
      b.triangle(k,k+2,k+3,level)
    }
  }
  // The purple belt consists of separate protruding florets. Each one
  // recedes into its own socket instead of contracting around the stalk.
  const flowers=tier?21:43
  for(let i=0;i<flowers;i++){
    const theta=a+i*golden
    const t=.51+.047*Math.sin(theta*2)+.079*Math.cos(i*.72)
    const out=ray(theta),edge=h.vec().crossVectors(axis,out)
    const base=at(t).addScaledVector(out,.86*width(t))
    const tip=base.clone().addScaledVector(out,radius*(.35+.073*Math.cos(i)))
    const level=Math.max(tier,i<6?0:i<13?1:2)
    const w=radius*(.19+.052*Math.sin(i*2.37))
    const n=out.clone().addScaledVector(axis,.289).normalize()
    const count=level===2?7:5
    const throat=tip.clone().addScaledVector(out,-radius*.126)
    const k=b.point(throat,n,m.flower,0,0,.633,base,level,.447)
    for(let j=0;j<count;j++){
      const phi=.3*theta+turn*j/count
      const len=w*(j%2?.742:1)
      const v=tip.clone().addScaledVector(edge,Math.cos(phi)*len).addScaledVector(axis,Math.sin(phi)*len)
        .addScaledVector(out,j%2?-w*.213:0)
      b.point(v,n,j%3?m.flower:m.rim,1,Math.cos(phi),j%2?.792:1.034,base,level,.447)
    }
    b.fan(k,count,level)
    // Two radial faces carry the rim right back into the seed cone.
    const stem=b.point(base,n,m.flower,0,0,.544,base,level,.447)
    b.triangle(stem,k,k+1,level)
    b.triangle(stem,k,k+4,level)
  }
  const fruitEnd=at(.97)
  spindle(b,h,fruitEnd,at(1.038),radius*.323,m.fruit,tier,.528,{sides:3})
  for(let i=0;i<8;i++){
    const angle=a+i*golden
    const level=Math.max(tier,i%3===0?0:i%3===1?1:2)
    const scale=.927+.32*Math.sin(angle*1.72)
    const segments=level===2?7:4
    for(let j=0;j<=segments;j++){
      const t=j/segments,theta=angle+t*.293*Math.sin(a+i)
      const out=ray(theta),edge=h.vec().crossVectors(axis,out)
      const q=at(scale*t*t*.738).addScaledVector(out,radius*1.94*Math.sin(t*2.253))
      const n=axis.clone().multiplyScalar(Math.cos(t*2.253)).addScaledVector(out,-1.23*t).normalize()
      const w=radius*(.106*(1-t)+.014)
      const k=b.point(q.clone().addScaledVector(edge,-w),n,m.bud,t,-1,.791,p,level,-.2)
      b.point(q.clone().addScaledVector(edge,w),n,thorn,t,1,1.05,p,level,-.2)
      if(j)b.strip(k,2,level)
    }
  }
  b.attach(mark,tier,p)
}

function spike(b,h,kind,p,a,length,m,tier){
  const hemp=kind==='hemp'
  const d=h.direction(a),r=length*(hemp?.108:.036)
  const head=h.step(p,d,(.088+.087*Math.sin(a))*length,length)
  const mark=b.mark()
  b.stalk([p,head],[r*.24,r*.071],m.stalk,tier)
  spindle(b,h,p,head,r*.67,m.fruit,tier,.517,{sides:4,rings:1,depth:.91})
  const count=hemp?13:19
  for(let i=0;i<count;i++){
    const t=(i+.5)/count,angle=a+i*golden,dir=h.direction(angle)
    const q=p.clone().lerp(head,t)
    const level=Math.max(tier,i%(hemp?3:4)===0?0:i%2?2:1)
    const spire=h.step(q,dir,r*(1.367-1.024*t),r*1.44)
    spindle(b,h,q,spire,r*(hemp?.554:.86),i%3?m.flower:m.rim,level,.422,{sides:3})
    if(hemp){
      const span=r*(2.76-1.61*t)
      leaflet(b,h,q,angle,span,span*.547,r*.736,m.leaf,Math.max(level,1),.282,{steps:1})
    }else if(i%3===1){
      corolla(b,h,spire,angle,1.032,r*.952,m,2,.422,4,0,false,q)
    }
    if(i%3===0)fruit(b,h,q,angle,r*1.67,r*.37,m,Math.max(level,1))
  }
  b.attach(mark,tier,p)
}

function fan(b,h,p,a,size,m,level){
  const mark=b.mark(),d=h.direction(a),center=h.step(p,d,.117*size,.037*size)
  b.stalk([p,center],[.003*size,.0024*size],m.stalk,level)
  const count=level===0?5:7
  for(let i=0;i<count;i++){
    const t=2*i/(count-1)-1
    const len=(.255-.144*t*t)*size
    const angle=a+t*2.01
    leaflet(b,h,center,angle,len,len*.173*Math.sin(angle*1.448),len*.192,m.leaf,level,.093,
      {steps:level===2&&size>.75?7:level===2?2:1,teeth:level===2?.116:0,arch:.146,roll:.31*Math.cos(angle)})
  }
  b.attach(mark,level,p)
}

function pinnate(b,h,p,a,size,m,level){
  const d=h.direction(a),len=.188*size
  const center=h.step(p,d,len,.049*size)
  const mark=b.mark()
  b.stalk([p,center],[.003*size,.0018*size],m.stalk,level)
  const pairs=level===2?5:level?3:2
  for(let i=0;i<pairs;i++){
    const t=.241+.69*i/(pairs-1)
    for(const s of [-1,1]){
      const node=p.clone().lerp(center,t+.024*s)
      const length=(.113-.062*t)*size
      const dir=a+s*(1.48-t*.92)
      leaflet(b,h,node,dir,length,.017*size,.044*size,m.leaf,level,.112,
        {steps:level===2?4:level?1:0,teeth:level===2?.269:0,roll:.31*s})
    }
  }
  leaflet(b,h,center,a,.053*size,.005,.038*size,m.leaf,level,.112,{steps:level===2?3:1})
  b.attach(mark,level,p)
}

function foliage(b,h,kind,p,a,t,size,m,level){
  const birth=.02+.3*t
  if(kind==='hemp')return fan(b,h,p,a,size,m,level)
  if(kind==='phacelia')return pinnate(b,h,p,a,size,m,level)
  if(kind==='tobacco'){
    const span=.548*size
    blade(b,h,p,a,span,span*(t*.68-.427),span*.512,m.leaf,level,birth,
      {ripple:.182,arch:.283-.091*t,full:.427})
  }else if(kind==='jerusalemArtichoke'){
    const span=.337*size
    const neck=h.step(p,h.direction(a),span*.231,span*.168)
    const start=b.mark()
    b.stalk([p,neck],[.0047,.003],m.stalk,level)
    blade(b,h,neck,a,span,span*(t*.236-.354),span*.59,m.leaf,level,birth,
      {ripple:.131,arch:.206,full:.335})
    b.attach(start,level,p)
  }else if(kind==='madder'){
    const count=level===2?6:5
    for(let i=0;i<count;i++){
      const angle=a+turn*i/count
      const l=size*(.131+.027*Math.sin(angle*3.328))
      leaflet(b,h,p,angle,l,.031*size*Math.sin(angle*2.7),.051*size,m.leaf,level,birth,
        {arch:.116,steps:level===2?3:level?1:0,roll:.328*Math.sin(angle)})
    }
  }else if(kind==='fullersTeasel'||kind==='corncockle'){
    const long=kind==='fullersTeasel'
    for(const s of [0,pi]){
      const span=size*(long?.302:.162)
      blade(b,h,p,a+s,span,span*(long?-.17+.31*t:.451),span*(long?.268:.162),m.leaf,level,birth,
        {arch:long?.261:.122,ripple:.129})
    }
  }else if(kind==='woad'||kind==='weld'){
    const weld=kind==='weld'
    const span=size*(weld?.229:.224)
    blade(b,h,p,a,span,span*(.086+t*.593),span*(weld?.165:.434),m.leaf,level,birth,
      {full:weld?.47:.388,ripple:weld?.17:.082})
  }else{
    const radish=kind==='oilRadish',wild=kind==='charlock'
    const span=size*(radish?.278:wild?.236:.216)
    blade(b,h,p,a,span,span*(.447*t-.133),span*(radish?.471:wild?.505:.41),m.leaf,level,birth,
      {cut:radish?.883:wild?.774:.537,full:radish?.61:wild?.538:.494,arch:.237})
  }
}

// Low rosettes overlap the spaces left by tall flowering stems. The longest
// pairs remain from a distance, while the crinkled margins stay close.
function crown(b,h,kind,path,heading,m,rng){
  const weld=kind==='weld',woad=kind==='woad',teasel=kind==='fullersTeasel'
  const corn=kind==='corncockle',wild=kind==='charlock'
  const span=teasel?.332:weld?.237:woad?.255:corn?.143:wild?.211:.192
  const width=teasel?.104:weld?.044:woad?.087:corn?.025:wild?.113:.079
  const cut=kind==='oilRadish'||wild?.82:kind==='mustard'?.48:.086
  for(let i=0;i<7;i++){
    const a=heading+golden*i+(rng()-.5)*.51
    const p=stemPoint(path,.029+.02*i)
    const size=.818+.226*rng()
    const rise=span*(.039+.18*Math.sin(a*2.517)+.031*i)
    const level=i===0||i===4?0:i%3===0?1:2
    blade(b,h,p,a,size*span,rise,width*size,m.leaf,level,-.083,
      {cut,ripple:.142,full:weld?.438:.568,arch:.153})
  }
}

// A lower pair of scrambling runners turns up at the end. Each whorl
// follows the tangent of that runner as the upper stems emerge above it.
function runners(b,h,root,heading,m,rng){
  for(const s of [-1,1]){
    const a=heading+s*(1.71+.589*rng()),d=h.direction(a)
    const level=s<0?1:2,start=b.mark()
    const path=[root,h.step(root,d,.098,.067,-.023*s),h.step(root,d,.187,.142,.051*s),
      h.step(root,d,.221,.276,.039*s),h.step(root,d,.226,.398,-.012*s)]
    b.stalk(path,[.0053,.0045,.0039,.003,.0019],m.stalk,level)
    for(let i=0;i<5;i++){
      const t=.21+.173*i
      const size=.984+.139*Math.sin(i*2.63)
      foliage(b,h,'madder',stemPoint(path,t),a+i*golden,t,size,m,i%2?level:2)
    }
    b.attach(start,level,root)
  }
}

export function industrialShape(kind,b,rng,h,variant=0){
  const {height}=industrialProfiles[kind]
  const m=palette(h,kind,variant)
  const tobacco=kind==='tobacco',sun=kind==='jerusalemArtichoke',hemp=kind==='hemp'
  const teasel=kind==='fullersTeasel',weld=kind==='weld',corn=kind==='corncockle'
  const madder=kind==='madder',scorpioid=kind==='phacelia'
  const length=teasel?.129:weld?.354:hemp?.246:0
  const thick=tobacco||sun||hemp||teasel
  const top=height-(length||height*.044)
  const heading=rng()*turn,root=h.vec(0,-.009,0)
  const spread=madder?.318:thick?.136:.105
  const stem=h.direction(heading)
  const peak=h.step(root,stem,spread*(.59+.32*rng()),top)
  const bend=spread*(rng()-.5)
  const path=madder?
    [root,h.step(root,stem,.127,.108,-.034),h.step(root,stem,.161,.241,-.056),
      h.step(root,stem,.177,.418,bend*.38),peak]:
    [root,h.step(root,stem,.21*spread,top*.329,bend*.718),h.step(root,stem,.47*spread,top*.66,bend),peak]
  const radius=tobacco?.019:sun?.014:hemp?.011:teasel?.0085:madder?.004:.0046
  b.stalk(path,path.map((p,i)=>radius*(1-.643*i/(path.length-1))),m.stalk,0,thick?4:3)
  if(madder)runners(b,h,root,heading,m,rng)
  else if(!hemp&&!sun&&!scorpioid&&!tobacco)crown(b,h,kind,path,heading,m,rng)
  const rows=tobacco?15:hemp?11:sun||weld?14:madder?9:scorpioid?6:teasel?6:8
  for(let i=0;i<rows;i++){
    const f=i/(rows-1)
    const t=.086+.816*f+.031*rng()
    const p=stemPoint(path,t)
    const angle=heading+i*(teasel||corn?pi*.5:golden)+.244*(rng()-.5)
    const size=(1.017+.186*Math.sin(pi*f)-.529*f*f)*(.934+.138*rng())
    const level=i===1||i===Math.floor(rows*.66)||tobacco&&i%4===2||madder&&i===4?0:
      i%4===3||!hemp&&!teasel&&!madder&&i===0?1:2
    foliage(b,h,kind,p,angle,t,size,m,level)
  }
  const branches=weld||hemp||madder||scorpioid||teasel||sun?3:corn?5:4
  for(let i=0;i<branches;i++){
    const a=heading+i*golden+.34*(rng()-.5)
    const d=h.direction(a),scale=i?.61+.271*rng():1
    const level=i===0?0:i===1&&!teasel&&!hemp?1:2
    const high=tobacco||sun
    const t=high?.881-.073*i:corn||kind==='charlock'?.756-.136*i:.784-.109*i
    const p=i?stemPoint(path,t):peak
    const rise=(top-p.y)*(.55+.352*rng())
    const span=(thick?.23:madder?.218:kind==='woad'?.181:.142)*(1+.115*i)*(.77+rng()*.327)
    const point=i?h.step(p,d,span,rise):peak
    const mark=b.mark()
    if(i){
      const knee=h.step(p,d,span*.544,rise*.309,span*.083)
      const shoulder=h.step(p,d,span*.861,rise*.668,span*.122)
      b.stalk([p,knee,shoulder,point],[radius*.534,radius*.422,radius*.354,radius*.235],m.stalk,level)
      if(!tobacco)foliage(b,h,kind,knee,a+.98,t,scale*.737,m,level)
    }
    if(teasel)teaselHead(b,h,point,a,length*scale,m,level)
    else if(length)spike(b,h,kind,point,a,length*scale,m,level)
    else if(corn)corncockle(b,h,point,a,scale,m,level)
    else if(sun)daisy(b,h,point,a,scale,m,level)
    else if(scorpioid)scorpion(b,h,point,a,scale,m,level)
    else bouquet(b,h,kind,point,a,scale,m,level)
    b.attach(mark,level,p)
  }
}
