import {leafBlade,crownTier} from './kitchen-leaf.js'
import {tuft,floret} from './botany.js'

const {sin,cos,PI}=Math,turn=2*PI,golden=PI*(3-Math.sqrt(5))

// Pitch includes the open span of the lower leaves. A cut leaves a
// separate set of young leaves or buds at the crown (organ 9).
export function greenProfiles(edible){
  const cut=(name,bed,height,pitch,color,traits)=>edible(name,bed,height,pitch,pitch*.45,
    bed==='potHerbs'?.26:.15,Math.min(3.2,1.35+height),3.12+height*1.72,color,0x928547,
    {harvest:'cut',greens:true,blooms:false,gardenLeaf:bed!=='potHerbs',...traits})
  return {
    orache:cut('Garden orache','leafBed',1.23,.65,0x7f3359),
    chard:cut('Swiss chard','leafBed',.52,.59,0x438440),
    spinach:cut('Spinach','leafBed',.245,.36,0x397533),
    goodKingHenry:cut('Good King Henry','leafBed',.63,.51,0x558140),
    sorrel:cut('Garden sorrel','leafBed',.65,.42,0x77a441),
    lettuce:cut('Butterhead lettuce','saladBed',.205,.39,0x85b845),
    endive:cut('Curly endive','saladBed',.267,.45,0x78a336),
    cornSalad:cut('Corn salad','saladBed',.105,.161,0x49864a),
    dill:cut('Dill','potHerbs',1.06,.39,0x659547,{blooms:true}),
    parsley:cut('Parsley','potHerbs',.34,.33,0x437d2b),
    lovage:cut('Lovage','potHerbs',1.26,.68,0x609032,{blooms:true}),
    chervil:cut('Chervil','potHerbs',.49,.34,0x73a944,{blooms:true}),
    caraway:cut('Caraway','potHerbs',.64,.38,0x527f38,{blooms:true}),
    coriander:cut('Coriander','potHerbs',.58,.36,0x6a9c46,{blooms:true}),
    rhubarb:cut('Rhubarb','perennialBed',.83,1.32,0x528640,{leafLoad:.127}),
    artichoke:cut('Globe artichoke','perennialBed',1.17,1.21,0x658778,{harvest:'head'}),
    asparagus:cut('Asparagus','perennialBed',.68,.46,0x678442)
  }
}

function crown(b,h,rng,radius,height,phase,compact,color){
  const mat=h.paint(color,0x9ca552,.93,9)
  for(let i=0;i<4;i++){
    const a=phase+i*golden
    b.blade(h.vec(),a,radius*(.73+rng()*.42),height*(.73+.26*rng()),height*.27,
      radius*.76,mat,0,compact?1:3,-.2,!compact,.3*sin(a))
  }
}

// A glaucous or glossy rosette. Generations spiral in toward the light.
// Wide red petioles and ivory midribs continue onto the leaf surface.
function rosette(name,b,h,rng,phase,compact){
  const red=name==='rhubarb',chard=name==='chard',salad=name==='lettuce',
    curly=name==='endive',lamb=name==='cornSalad',sour=name==='sorrel',henry=name==='goodKingHenry'
  const [radius,height,count,halfWidth,fresh,light]={
    rhubarb:[.64,.74,10,.207,0x437b34,0x82a432],chard:[.306,.49,13,.091,0x24603a,0x619635],
    spinach:[.199,.222,14,.054,0x225d30,0x60a13c],lettuce:[.194,.197,23,.086,0x62a53e,0xc0d951],
    endive:[.225,.25,25,.056,0x488935,0xc5d951],cornSalad:[.086,.1,12,.022,0x347438,0x77ad47],
    sorrel:[.21,.293,12,.036,0x59882e,0x95b637],goodKingHenry:[.242,.326,11,.083,0x437533,0x849f3c]
  }[name]
  const stalkColor=red?0xb6303a:chard?[0xb5224a,0xe39c21,0xe1dfac][Math.floor(rng()*3)]:0x98b551
  const stalk=h.paint(stalkColor,0xb5804c,.61)
  const rib=red||chard?h.paint(red?0xd4a45d:stalkColor,0xcca455,.63,1):null
  const palette=[fresh,light].map(c=>h.paint(c,0xa48f3e,.76,1))
  crown(b,h,rng,radius*.28,height*.235,phase,compact,light)
  for(let i=0;i<count;i++){
    const u=i/(count-1),a=phase+i*golden+.34*(rng()-.5),d=h.direction(a)
    const span=radius*(1-(salad?.96:.81)*u)*(.89+.2*rng())
    const y=height*(.14+.86*Math.sin(1.95*u))*(.857+.12*rng()+(i===count-1?.069:0))
    const reach=red?.46:chard?.32:sour||henry?.28:salad||curly?.03:.155
    const base=h.step(h.vec(),d,span*reach,y*(red?.78:chard?.41:reach))
    const material=palette[+(u>.62||i%5===3)]
    // Draw the same dimensions for every distance, even for an omitted
    // leaf, so the petioles and the outer silhouette keep their positions.
    const rank=red&&i===count-2?0:crownTier(i,count),tier=compact?0:rank
    const joint=h.vec(),birth=-.16+.42*u
    const w=halfWidth*(1.09-.37*u)*(.9+.16*rng())
    const size=rib?(red?.014:.009)*(.92+.17*rng()):0
    const arch=height*(red?.25:salad?.19:.15)*(.72+.46*rng())*(1-.46*u)
    if(compact&&rank===2)continue
    const mark=b.mark()
    if(rib){
      b.stalk([joint,base],[size*1.18,size*.83],stalk,tier,compact?3:5,birth,joint)
    }else b.thread(joint,base,w*.174,a+PI*.5,stalk,tier,birth,.7)
    const length=span*(1-reach)
    const rise=y-base.y,bow=span*.098*sin(a*3.1)
    const tipCurl=salad?radius*(.43+.985*u):0
    leafBlade(b,h,base,a,material,{reach:length,rise,arch,tipCurl,
      width:w,bow,roll:sin(a*1.27)*(salad?.23:.39),pucker:chard||salad?.057:.018,cup:salad?.294:curly?.29:red?-.17:.117,
      ripple:curly?.51:red?.18:chard?.24:lamb?.046:.10,
      fullness:salad?.41:chard?.53:red?.43:henry?.61:lamb?.39:.67,flare:red?-.59:henry||sour?-1.27:salad||lamb?.94:.32,
      neck:red?.27:.08,lobes:curly?6:red?4:henry?2:0,depth:curly?.59:.18,
      level:tier,birth,compact,joint,steps:curly||red?16:salad||chard?14:lamb?8:12,
      cols:rib?7:salad?9:5,rib,rounded:!!rib||salad,vein:rib?.16:.09,
      frill:curly?.009:chard?.004:0})
    b.attach(mark,tier,joint)
  }
  if(sour||henry)spike(b,h,h.vec(),phase,henry?.608:.671,henry?0x9aa54c:0xa14a33,compact)
}

// A branched panicle reads first as interrupted masses, then as whorls.
function spike(b,h,base,a,height,color,compact){
  const stem=h.paint(0x779443,0xaa8452,.53),seed=h.paint(color,0x87512c,.73,2)
  const d=h.direction(a),end=h.step(base,d,.14*height,height)
  b.stalk([base,end],[height*.0054,height*.0025],stem,0,3,-.2)
  for(let i=0;i<7;i++){
    const u=i/6,r=height*(.073-.064*u),angle=a+golden*i
    const p=base.clone().lerp(end,.58+.42*u)
    const q=h.step(p,h.direction(angle),r,height*(.14-.093*u))
    b.thread(p,q,height*.013,angle+PI/2,seed,0,.39,.32)
    if(compact)continue
    for(let j=1;j<=6;j++){
      const c=p.clone().lerp(q,j/6)
      tuft(b,h,c,height*.009,height*.015,seed,j%2?1:2,angle+j,4,.39,c)
    }
  }
}

function orache(b,h,rng,variant,phase,compact){
  const stem=h.paint([0xa7395c,0x829444,0x9b5431][variant],0xb85e3b,.49)
  const shades=[[0x712247,0xcd3860],[0x659641,0xa0bc50],[0x974559,0xe27546]][variant]
  const leaves=shades.map(c=>h.paint(c,0xa04d35,.74,1))
  crown(b,h,rng,.112,.12,phase,compact,shades[1])
  const base=h.vec(),d=h.direction(phase),top=h.step(base,d,.105,.94)
  const at=t=>h.step(base,d,.105*t*t,.94*t,.041*sin(PI*t))
  const path=Array.from({length:11},(_,i)=>at(i*.1))
  b.stalk(path,path.map((_,i)=>.009-i*.00059),stem,0,compact?3:5,-.2)
  for(let i=1;i<10;i++){
    const p=path[i],a=phase+i*golden+.31*rng(),size=1.135-.057*i
    const twig=h.step(p,h.direction(a),size*.113,.09+.041*rng())
    b.stalk([p,twig],[size*.0042,size*.0022],stem,0,3,-.2)
    for(let j=0;j<3;j++){
      const lift=rng()
      if(j&&compact)continue
      const tier=j===0?0:j===1&&i%2?1:2,angle=a+(j===0?0:j===1?1.18:-1.3)
      const q=j?twig.clone().lerp(p,.27*j):twig
      const w=size*(j?.062:.086)
      leafBlade(b,h,q,angle,leaves[(i+j)%2],{reach:2.17*w,rise:w*(lift-.36),arch:.68*w,
        width:w,level:tier,birth:.05+.26*i/10,steps:10,lobes:2,depth:.185,neck:.25,flare:-1.67,
        roll:.54*sin(i+angle),ripple:.11,cup:.18,compact})
    }
  }
  for(let i=0;i<4;i++){
    const a=phase+i*golden+.92,origin=path[i+1],dir=h.direction(a)
    const end=h.step(origin,dir,.18+.07*rng(),.37+.18*rng())
    b.stalk([origin,end],[.004,.0016],stem,0,3,-.2)
    for(let j=0;j<5;j++){
      const p=origin.clone().lerp(end,.24+.19*j),w=.064-.008*j
      leafBlade(b,h,p,a+(j%2?1.13:-1.13),leaves[j%2],{reach:2.31*w,rise:.87*w,arch:.55*w,
        width:w,level:compact||j===2?0:j%2?1:2,birth:.16,steps:8,lobes:2,depth:.17,neck:.18,
        flare:-1.6,roll:.34*cos(a+j),compact})
    }
  }
  spike(b,h,top,phase,.28,variant===1?0xbfc561:0xc8364c,compact)
}

// Compound leaves share one bent rachis. Thin leaves split a second time
// in the close model. The same stem carries the distant umbrella.
function dividedLeaf(b,h,p,angle,r,mat,level,compact,rounded){
  const d=h.direction(angle),right=h.across(d),roll=.47*sin(angle*1.88)
  const up=h.vec(-.39*d.x,1,-.39*d.z).addScaledVector(right,-roll).normalize()
  const across=h.vec().crossVectors(d,up).normalize()
  const rim=compact?[[.19,.25],[.64,.52],[1,0]]:rounded?
    [[.13,.19],[.32,.42],[.53,.61],[.66,.47],[.62,.26],[.86,.42],[1,.31],[1.06,.08],[1,0]]:
    [[.19,.125],[.36,.41],[.58,.65],[.54,.43],[.69,.45],[.58,.232],[.76,.32],[.93,.32],[.88,.159],[1.07,0]]
  const center=b.point(h.step(p,d,.44*r,.31*r),up,mat,.44,0,1.14,p,level,.064)
  let prev=b.point(p,up,mat,0,0,.62,p,level,.064)
  const first=prev
  for(const s of [-1,1]){
    for(let j=0;j<rim.length;j++){
      const [x,w]=rim[s<0?j:rim.length-j-1]
      if(s>0&&!j)continue
      const side=s*w*(1+.138*sin(j*2.7+angle))
      const q=h.step(p,d,x*r,r*(.39*x+.134*sin(PI*x)-.18*w*w))
        .addScaledVector(across,side*r)
      const n=up.clone().addScaledVector(across,side*.77).addScaledVector(d,x-.42).normalize()
      const v=b.point(q,n,mat,x,side*1.5,.76+.34*x-.09*w,p,level,.064)
      b.triangle(center,prev,v,level)
      prev=v
    }
  }
  b.triangle(center,prev,first,level)
}

function herb(name,b,h,rng,phase,compact){
  const dill=name==='dill',parsley=name==='parsley',large=name==='lovage'
  const fine=dill||name==='caraway',broad=parsley||large
  const [height,span,fresh]={
    dill:[1.06,.186,0x67945b],parsley:[.34,.154,0x3c7727],lovage:[1.26,.331,0x507934],
    chervil:[.49,.161,0x79a746],caraway:[.64,.183,0x477d3c],coriander:[.58,.172,0x57953a]
  }[name]
  const stalk=h.paint(dill?0x90aa65:0x7d9d43,0xbb9345,.58)
  const green=h.paint(fresh,0xae9a41,.84,1)
  const bloom=h.paint(dill||large?0xe5d350:0xfff8dd,0xe7d593,.83,3)
  const fruit=h.paint(0x9cad57,0x977140,.56,4)
  crown(b,h,rng,span*.48,height*.135,phase,compact,fresh)
  const stemTop=h.step(h.vec(),h.direction(phase),.22*span,height*.878)
  const start=h.vec()
  if(!parsley)b.stalk([start,stemTop],[large?.009:.004,large?.004:.0016],stalk,0,compact?3:5,-.2)
  const count=parsley?15:large?12:10
  for(let i=0;i<count;i++){
    const u=i/count,a=phase+i*golden+.433*rng(),d=h.direction(a)
    const p=parsley?start:start.clone().lerp(stemTop,.072+u*.738)
    const len=span*(1.09-.44*u)*(.89+.27*rng())
    const rise=parsley?height*(.32+.52*u+.075*sin(i)):height*(.234-.12*u)
    const q=h.step(p,d,len,rise)
    const tier=i>=3&&i!==count-1&&i%3===0?1:0
    if(compact&&(tier||i===4||i===7||i===5&&!parsley))continue
    const mark=b.mark()
    b.stalk([p,q],large?[.005,.002]:[.0029,.0015],stalk,tier,3,-.2)
    const pairs=compact?2:fine?5:broad?2:3
    for(let j=0;j<=pairs;j++){
      const t=parsley?.61+.39*j/pairs:.28+.72*j/pairs
      const origin=p.clone().lerp(q,t)
      for(const sign of j===pairs?[0]:[-1,1]){
        const heading=a+sign*(1.12-.49*t)
        const r=len*(parsley?.75-.21*t:large?.664-.154*t:.49-.182*t)*(1+.17*sin(a+sign))
        const detail=parsley&&i%3===2&&sign||!fine&&!broad&&j===2&&i%2
        const secondary=j%2&&j!==pairs||j===pairs&&i>2&&i%3===1
        const k=compact?0:detail?2:secondary?1:tier
        if(compact&&j%2&&sign)continue
        const tip=h.step(origin,h.direction(heading),r,.45*r)
        if(fine||name==='coriander'&&i>5){
          const width=r*(dill?.115:.208)
          b.thread(origin,tip,compact?width*2:width,heading+PI*.5,green,k,.1,.32,p)
          if(!compact)for(let l=0;l<4;l++){
            const start=origin.clone().lerp(tip,.28+.13*l)
            const a=heading+(l%2?1:-1)*.84
            const point=h.step(start,h.direction(a),r*(.45-.05*l),r*.32)
            b.thread(start,point,width*.49,a+PI/2,green,2,.1,.26,start)
          }
        }else if(!large){
          dividedLeaf(b,h,origin,heading,r,green,k,compact,name==='coriander')
        }else if(compact||k===0&&i%2===0&&j!==pairs){
          b.blade(origin,heading,r,r*.44,r*.19,r*.68,green,k,compact?1:3,.09,false,.2)
        }else{
          leafBlade(b,h,origin,heading,green,{reach:r,rise:r*.39,arch:r*.22,width:r*(broad?.38:.31),
            lobes:large?3:4,depth:large?.185:.56,roll:.48*sin(i+j),flare:large?.18:.71,
            level:k,steps:8,birth:.09,compact})
        }
      }
    }
    b.attach(mark,tier,p)
  }
  if(parsley)return
  for(let i=0;i<3;i++){
    const p=i?stemTop.clone().multiplyScalar(.59+.081*i):stemTop
    const a=phase+golden*i
    const q=i?h.step(p,h.direction(a),span*.81,height*.169):p
    const r=span*(i?.257:.397),count=i?7:11
    if(i)b.stalk([p,q],[r*.049,r*.028],stalk,0,3,-.2)
    for(let j=0;j<count;j++){
      const angle=a+j*golden,rad=r*Math.sqrt((j+.25)/count)
      const point=h.step(q,h.direction(angle),rad,1.08*r-.26*rad*rad/r)
      const tier=j%3&&j!==1?1:0
      if(compact&&tier)continue
      const mark=b.mark()
      b.stalk([q,point],[.024*r,.015*r],stalk,tier,3,-.17)
      tuft(b,h,point,.236*r,.105*r,bloom,tier,angle,4,.2)
      if(!compact){
        for(let l=0;l<4;l++){
          const spin=angle+l*turn/4,offset=h.direction(spin)
          const c=h.step(point,offset,r*.187,r*.063)
          floret(b,h,c,h.vec(0,1,0),r*.099,bloom,2,spin,null,5,.2)
        }
        tuft(b,h,point,.106*r,.109*r,fruit,tier,angle,4,.2)
      }
      b.attach(mark,tier,q)
    }
  }
}

function globe(b,h,rng,phase,compact){
  const leaf=h.paint(0x608973,0x917d40,.69,1),stem=h.paint(0x88a06b,0x9c8337,.62)
  const outer=h.paint(0x507754,0x535f3f,.75,2),inner=h.paint(0x9dac61,0x917394,.71,2)
  const base=h.vec(),apex=h.step(base,h.direction(phase),.086,1.01)
  b.stalk([base,apex],[.023,.014],stem,0,compact?4:7,-.2)
  for(let i=0;i<14;i++){
    const t=i/14,a=phase+i*golden+rng()*.24,origin=base.clone().lerp(apex,t**2*.79)
    const tier=crownTier(i,14),rise=.107+.22*rng()
    if(compact&&tier===2)continue
    leafBlade(b,h,origin,a,leaf,{reach:.595-.29*t,rise,arch:.127,
      width:.114-.061*t,roll:.51*sin(a),ripple:.154,depth:.71,lobes:6,steps:22,
      neck:.037,flare:-.42,compact,level:tier})
  }
  for(let j=0;j<3;j++){
    const a=phase+j*golden,side=j>0
    const base=apex.clone().multiplyScalar(side?.42+.107*j:1)
    const at=side?h.step(base,h.direction(a),.219,.289):base
    if(side)b.stalk([base,at],[.011,.008],stem,0,3,-.2)
    const r=side?.066:.091
    const center=at.clone().add(h.vec(0,r*.73,0))
    tuft(b,h,center,r*.768,r*.92,outer,0,a,compact?5:9,.292,at)
    if(compact)continue
    for(let i=0;i<26;i++){
      const t=i/26,angle=a+i*golden
      const origin=h.step(at,h.direction(angle),r*(.34+.42*sin(t*PI)),t*r*1.19)
      const mat=t>.57?inner:outer
      leafBlade(b,h,origin,angle,mat,{reach:r*(.72-1.11*t),rise:r*.81,width:r*(.42-.21*t),
        arch:-.066*r,cup:.51,roll:.12*sin(angle),ripple:.023,tipCurl:r*1.08,
        level:i%2?2:1,steps:6,birth:.292,joint:at})
    }
  }
}

function spears(b,h,rng,phase,compact){
  const stem=h.paint(0x92b663,0x659449,.6),bract=h.paint(0x6a8e46,0x794865,.69,1)
  const crown=h.paint(0x77994c,0x815b62,.58,9)
  for(let i=0;i<11;i++){
    const a=phase+i*golden,d=h.direction(a)
    const base=h.step(h.vec(),d,Math.sqrt((i+.25)/11)*.157,0)
    const length=i>7?.046+.041*rng():.18+.48*rng()
    const tip=h.step(base,d,length*(rng()-.3)*.17,length)
    const r=.009+.006*rng(),mat=i>7?crown:stem
    const neck=tip.clone().lerp(base,Math.min(.5,.041/length))
    b.stalk([base,neck,tip],[r,r*.83,r*.19],mat,0,compact?3:5,-.2,base)
    if(compact)continue
    for(let j=0;j<(i>7?4:14);j++){
      const angle=a+j*golden,t=j<5?.07+j*.149:.67+(j-5)*.032
      const p=base.clone().lerp(tip,t).addScaledVector(h.direction(angle),r*(t>.75?.69:.89))
      leafBlade(b,h,p,angle,i>7?crown:bract,{reach:r*(j<5?.64:-.37),rise:Math.min(length*.081,r*1.86),
        width:r*.58,arch:r*.07,tipCurl:r*1.74,level:2,steps:4,ripple:.01,birth:-.2,joint:base})
    }
  }
}

export function greenShape(name,b,rng,h,variant,compact){
  const phase=variant*1.27+rng()*2.2
  if(name==='orache')return orache(b,h,rng,variant,phase,compact)
  if(name==='artichoke')return globe(b,h,rng,phase,compact)
  if(name==='asparagus')return spears(b,h,rng,phase,compact)
  if(['dill','parsley','lovage','chervil','caraway','coriander'].includes(name)){
    return herb(name,b,h,rng,phase,compact)
  }
  rosette(name,b,h,rng,phase,compact)
}
