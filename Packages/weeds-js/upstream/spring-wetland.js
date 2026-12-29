// Spring wetland and woodland plants. Geometry is authored in metres; each
// organ is placed in the builder's shared far, middle, or near index tier.
import {blade,tuft,floret} from './botany.js'
const pi=Math.PI, turn=pi*2, golden=2.39996323

export function springWetlandShape(kind,b,rng,h,variant=0){
  if(!Number.isInteger(variant)||variant<0||variant>2)throw new RangeError('Plant variant must be 0, 1 or 2')
  if(kind==='meadowsweet')return meadowsweet(b,rng,h,variant)
  if(kind==='purpleLoosestrife')return purpleLoosestrife(b,rng,h,variant)
  if(kind==='duckweed')return duckweed(b,rng,h,variant)
  if(kind==='wildGarlic')return wildGarlic(b,rng,h,variant)
  if(kind==='woodAnemone')return woodAnemone(b,rng,h,variant)
  if(kind==='fiddlehead')return fiddlehead(b,rng,h,variant)
  throw new RangeError(`Unknown spring wetland plant: ${kind}`)
}

function meadowsweet(b,rng,h,v){
  const {vec,direction,step,paint,leaf,flower}=h
  const stem=paint(0x788047,0x96663c,.44)
  const foliage=[0x426937,0x5c803d,0x72954a].map(c=>paint(c,0xa18b55,.76,leaf))
  const ivory=paint([0xfff2d8,0xfffcdd,0xffefd0][v],0xceaa71,.79,flower)
  const butter=paint(0xf0d095,0xb18a52,.64,flower)
  const pale=paint(0xfff8ec,0xf0cb98,.81,flower)
  const phase=.53+v*1.14,axis=direction(phase)
  const at=t=>step(vec(),axis,.072*t*t+.029*Math.sin(5.2*t),t*[1.095,1.14,1.03][v],.022*Math.sin(4.5*t))
  b.stalk([0,.23,.49,.73,.85,1].map(at),[.007,.0065,.005,.004,.0028,.0018],stem,0,4)
  // Opposite serrated leaflets and a large terminal lobe.
  for(let i=0;i<6;i++){
    const tier=i<3?0:i<5?1:2,start=b.mark()
    const base=at(.069+i*.104),a=phase+i*golden,d=direction(a)
    const length=.163-.012*i
    const mid=step(base,d,length*.48,.064),end=step(base,d,length,.073+.022*Math.sin(i+v))
    b.stalk([base,mid,end],[.0024,.0016,.00085],stem,tier,3)
    for(let j=0;j<3;j++)for(const side of [-1,1]){
      const pos=base.clone().lerp(mid,.49+j*.39)
      if(j===2)pos.copy(mid).lerp(end,.58)
      const scale=1-.059*i+.07*j
      blade(b,h,pos,a+side*(1.15-.17*j),.078*scale,-.012+.019*rng(),.052*scale,
        foliage[(i+j)%3],tier,.022,phase+j+side,.16,tier?6:4)
    }
    blade(b,h,end,a,.103,-.026,.08,foliage[i%3],tier,.034,phase+i,.23,7)
    b.attach(start,tier,base)
  }
  // The tallest, central panicle ends directly on the stalk. Smaller
  // panicles spread around it at successively lower forks.
  for(let i=0;i<9;i++){
    const a=phase+i*golden+(rng()-.5)*.24,level=i===4||i===7?1:0,start=b.mark()
    const base=at(.61+.038*i),size=.8+.24*rng()
    const d=direction(a),span=(.195-.014*i)*size
    const end=i===8?at(1):step(base,d,span,.132+.032*rng())
    const bend=base.clone().lerp(end,.56);bend.y+=.024
    if(i!==8)b.stalk([base,bend,end],[.0029,.0021,.0011],stem,level,3,.11)
    if(i<5)blade(b,h,base,a-.32,.089,.028,.034,foliage[0],Math.max(level,1),.012,a,.15,4)
    for(let j=0;j<5;j++){
      const theta=a+golden*j,branch=direction(theta)
      const stemStart=b.mark(),fork=bend.clone().lerp(end,.39+.117*j),tier=j===0?level:Math.max(level,j<3?0:j===3?1:2)
      const p=j===0?end:step(fork,branch,(.036+.024*rng())*size,.022+.024*rng())
      if(j)b.thread(fork,p,.0028,theta+pi*.5,stem,tier,.13,.43,fork)
      const r=(j?.026:.034)*size
      tuft(b,h,p,r,r*.79,j%3===1?butter:ivory,tier,theta,7)
      for(let k=0;k<4;k++){
        const angle=theta+k*golden,side=direction(angle)
        const q=step(p,side,r*(.5+.15*k),r*(.58+.29*Math.sin(angle*5.7)))
        const detail=Math.max(tier,k===0?0:k<3?1:2),budStart=b.mark()
        tuft(b,h,q,r*(.42+.18*rng()),r*.46,k%2?pale:ivory,detail,angle,4)
        if(k===2||k===3)floret(b,h,q,side.clone().addScaledVector(vec(0,1,0),1),r*.74,pale,2,angle,butter,5)
        b.attach(budStart,detail,p)
      }
      b.attach(stemStart,tier,fork)
    }
    b.attach(start,level,base)
  }
}

function purpleLoosestrife(b,rng,h,v){
  const {vec,direction,step,paint,leaf,flower}=h
  const stem=paint([0x626e38,0x76473b,0x6a7645][v],0x927c43,.46)
  const greens=[paint(0x426b36,0x8c8550,.78,leaf),paint(0x698942,0x9f9050,.77,leaf)]
  const petals=paint([0xba419c,0xa23e92,0xb5397c][v],0x913e6b,.8,flower)
  const lips=paint([0xe476bd,0xd66bb0,0xe275a2][v],0xae547a,.81,flower)
  const buds=paint(0x832e62,0x916347,.55,flower)
  const phase=.53*v+rng()*.64,axis=direction(phase)
  const at=t=>step(vec(),axis,.055*t*t,1.25*t,.026*Math.sin(t*pi))
  const stalk=[at(0),at(.23),at(.48),at(.7)]
  b.stalk(stalk,[.0074,.006,.0044,.0036],stem,0,4)
  // Rotate each pair a quarter turn. The middle of the blade lifts and
  // its tip bends down as it reaches the edge of the clump.
  for(let i=0;i<11;i++){
    const t=.054+i*.057,p=at(t),a=phase+i*1.738+.31*(rng()-.5)
    for(const side of [0,pi]){
      const len=(.152-.006*i)*(.9+.21*rng())
      blade(b,h,p,a+side,len,.011+.035*rng(),.039-.0012*i,greens[(i+v)%2],
        i%3!==2?0:1,.032+.025*rng(),i+side+.13*v,0,5)
    }
  }
  for(let r=0;r<[3,4,2][v];r++){
    const a=phase+golden*r,d=direction(a)
    const base=at(r?.41+.061*r:.7)
    const start=r?step(base,d,.107+.035*rng(),.243-.013*r):base
    const tip=r?step(start,d,.036+.04*rng(),.192+.061*rng()):at(1)
    if(r){
      const mid=base.clone().lerp(start,.66)
      mid.y-=.03
      b.stalk([base,mid,start],[.0036,.003,.0027],stem,0,3,.12)
      for(let j=0;j<4;j++)blade(b,h,base.clone().lerp(start,(j+1)*.18),a+(j%2?1.12:-1.12),
        .091,.039,.028,greens[j%2],1,.027,a+j,0,4)
    }
    const count=r?10:14
    b.stalk([start,tip],[.0033,.0012],stem,0,4,.12)
    for(let i=0;i<count;i++){
      const t=i/(count-1),angle=a+golden*i+(rng()-.5)*.24
      const center=start.clone().lerp(tip,t),scale=(r?.88:1)*(.78+.36*Math.sin(pi*t))*(1-.63*t**4)
      // Dark bracts between staggered whorls break up the spike outline.
      const k=i===count-1?buds:i%3===0?petals:buds
      tuft(b,h,center,.0165*scale,.019*scale,k,0,angle,5)
      const side=direction(angle),q=step(center,side,.016*scale,.006*scale)
      tuft(b,h,q,.0118*scale,.012*scale,petals,0,angle,4)
      for(let j=0;j<3;j++){
        const theta=angle+j*2.08,directionOut=direction(theta)
        const p=j===0?q:step(center,directionOut,.014*scale,.0065*scale)
        const tier=j===0&&i%2===0?0:j===1||!j?1:2
        if(j)tuft(b,h,p,.009*scale,.012*scale,j===1?lips:petals,tier,theta,4)
        const face=directionOut.clone();face.y=.22+.53*rng()
        floret(b,h,p,face,.0145*scale,(j+i)%2?lips:petals,tier,theta,null)
      }
    }
  }
}

function duckweed(b,rng,h,v){
  const {vec,direction,paint,leaf}=h
  const mats=[0x70aa38,0x9abb50,0x588f39,0x8dbb38].map(c=>paint(c,0xa0a24f,.61,leaf))
  const up=vec(0,1,0),phase=v*1.65+rng()*.42
  // Follow an open crescent around a gap. Each family has one large oval
  // frond and several smaller ones connected at the same narrow neck.
  for(let i=0;i<10;i++){
    const angle=phase+i*.513+.081*rng()
    const center=direction(angle).multiplyScalar((.077+.023*Math.sin(i*3.1+v))*(i===9?1.37:1))
    center.z*=.78
    const n=3+(i+v)%4
    for(let j=0;j<n;j++){
      const a=i+golden*j+phase
      const base=center.clone().addScaledVector(direction(a),.007+.017*rng())
      base.y=.00029+.0016*rng()
      for(let k=0;k<3;k++){
        const d=direction(a+k*2.15+.46*rng()),side=vec(-d.z,0,d.x)
        const scale=(k===0?1:k===1?.77:.56)*(.92+.26*rng())
        const size=.017*scale*(i===9?.81:1)
        const tier=j<3&&k<2?0:k<2||j%2?1:2
        const mat=mats[(i+j+k)%4],count=tier===0?5:7
        const hub=base.clone().addScaledVector(d,size*.53)
        hub.y+=.00057
        const index=b.point(hub,up,mat,.44,0,1.08,base,tier,-.2)
        for(let l=0;l<count;l++){
          const theta=turn*l/count+pi,co=Math.cos(theta),si=Math.sin(theta)
          const p=base.clone().addScaledVector(d,size*(.5+.5*co)).addScaledVector(side,size*si*(.4+.064*co))
          p.y+=.00034*(.5+co*.48)
          b.point(p,up.clone().addScaledVector(side,si*.21).normalize(),mat,.5+.5*co,si,.87+.11*co,base,tier,-.2)
        }
        b.fan(index,count,tier)
      }
    }
  }
}

function wildGarlic(b,rng,h,v){
  const {vec,direction,step,paint,leaf,flower}=h
  const bladeColors=[0x3e7732,0x52963f,0x72a846,0x316934].map(c=>paint(c,0x9a8d46,.83,leaf))
  const stem=paint(0x64863b,0xa8944d,.45),white=paint(0xfffcf4,0xe2c890,.79,flower)
  const pollen=paint(0xc9a73e,0xb59654,.58,flower),bud=paint(0xd8e7ae,0xad984d,.73,flower)
  const phase=v*.48+rng()*pi
  for(let i=0;i<8;i++){
    const a=phase+i*golden+(rng()-.5)*.37,size=.79+.24*rng()
    const outer=.27+.73*((i*3)%8)/7,base=step(vec(),direction(a),.014*outer,.002)
    // The broad supple leaves overlap at the ground but keep open tips.
    blade(b,h,base,a,(.121+.143*outer)*size,(.178-.16*outer)*size,
      (.082+.018*rng())*size,bladeColors[(i+v)%4],i<4?0:i<6?1:2,
      .052+.048*rng(),i*1.31+phase,0,i<4?6:8)
  }
  const d=direction(phase+.37),foot=step(vec(),d,.012,-.003)
  const top=step(foot,d,.019,[.258,.24,.271][v],.012)
  const mid=step(foot,d,.002,top.y*.5)
  b.stalk([foot,mid,top],[.0036,.003,.0019],stem,0,4,.09)
  for(let i=0;i<17;i++){
    const theta=i*golden+phase,ray=direction(theta),t=(i+.5)/17
    const tip=step(top,ray,.041*Math.sqrt(1-t*t),.04*t-.003+.004*rng())
    const stalkTier=i%3===0?0:i%3===1?1:2,start=b.mark()
    b.thread(top,tip,.0017,theta+pi*.5,stem,stalkTier,.22,.48,top)
    const n=ray.clone().multiplyScalar(1-t);n.y=.57+.59*t
    if(i===11||i===15)tuft(b,h,tip,.0047,.008,bud,stalkTier,theta,5,.3)
    else floret(b,h,tip,n,.0135+.0024*rng(),white,stalkTier,theta,pollen,6,.29)
    b.attach(start,stalkTier,top)
  }
}

function woodAnemone(b,rng,h,v){
  const {vec,direction,step,paint,leaf,flower}=h
  const foliage=[0x3c7541,0x679448,0x659842].map(c=>paint(c,0xa99a64,.79,leaf))
  const stem=paint(0x658047,0x9e7940,.43)
  const white=paint(0xfffcf6,0xe5d6c6,.82,flower),blush=paint(0xffe6eb,0xe3b7aa,.76,flower)
  const pollen=paint(0xefaa19,0xd18d35,.56,flower),anther=paint(0xf6d649,0xd9a334,.53,flower)
  const root=vec(),phase=.3*v+rng()*turn,axis=direction(phase)
  const whorl=step(root,axis,.004,.076),bend=step(root,axis,.013,.126)
  const scape=step(root,axis,.024,[.155,.168,.143][v],.004)
  b.stalk([root,whorl,bend,scape],[.0024,.0019,.0015,.0011],stem,0,4)
  for(let i=0;i<3;i++){
    const a=phase+i*turn/3+(rng()-.5)*.24,p=step(whorl,direction(a),.018,.006)
    b.stalk([whorl,p],[.0011,.00069],stem,0,3)
    for(let j=-2;j<=2;j++){
      const len=.077-.014*Math.abs(j),angle=a+j*.48
      blade(b,h,p,angle,len,-.016+.018*rng(),.036-.005*Math.abs(j),foliage[(i+3+j)%3],
        Math.abs(j)<2?0:1,.018+.012*rng(),i+j+phase,.21,5)
    }
  }
  const n=vec(.44+.3*Math.cos(phase),.86,.42*Math.sin(phase)+.27).normalize()
  const u=vec().crossVectors(n,vec(0,0,1)).normalize(),w=vec().crossVectors(n,u)
  const count=[6,7,5][v],radius=[.026,.023,.024][v]
  for(let i=0;i<count;i++){
    const a=phase+turn*i/count,d=u.clone().multiplyScalar(Math.cos(a)).addScaledVector(w,Math.sin(a))
    const ray=d.clone().addScaledVector(n,.038+.13*Math.cos(2.4*i+phase)).normalize()
    b.petal(scape,ray,n,radius*(.92+.11*rng()),i%3?white:blush,0,.24,scape)
  }
  tuft(b,h,scape.clone().addScaledVector(n,.0031),.0064,.0042,pollen,0,phase,8,.24)
  for(let i=0;i<14;i++){
    const a=i*golden,ray=u.clone().multiplyScalar(Math.cos(a)).addScaledVector(w,Math.sin(a))
    const p=scape.clone().addScaledVector(ray,.005+.0024*rng()).addScaledVector(n,.005+.002*rng())
    b.thread(scape,p,.00085,a,pollen,1,.26,.56,scape)
    tuft(b,h,p,.0012,.0014,anther,2,a,4,.26)
  }
  if(v!==1){
    const stamp=b.mark(),d=direction(phase+2.3),p=step(root,d,.012,.085),tip=step(root,d,.047,.119)
    const bend=step(p,d,.019,.053)
    b.stalk([root,p,bend,tip],[.0019,.0016,.001,.00083],stem,1,3,.13)
    tuft(b,h,tip,.0085,.012,blush,1,phase)
    b.attach(stamp,1,root)
    for(let i=0;i<4;i++)blade(b,h,tip,phase+i*pi*.5,.007,-.009,.005,foliage[0],2,.003,i,0,3)
  }
}

function fiddlehead(b,rng,h,v){
  const {vec,direction,step,paint,leaf}=h
  const stem=paint([0x6da141,0x599248,0x709445][v],0x987947,.48)
  const frond=paint(0x589538,0xb0a04e,.81,leaf),newLeaf=paint(0xa6c65c,0xbdac52,.79,leaf)
  const scales=paint(0xba8640,0x977342,.41,leaf)
  const root=vec(),phase=.24+v*.39,d=direction(phase)
  const path=[root,step(root,d,.005,.084),step(root,d,.012,.154)]
  const center=step(root,d,.066,.235-.011*v)
  const radii=[.0069,.0063,.0057]
  // A tightening spiral in a nearly upright plane. Its outer tangent
  // continues the rachis into the roll without a corner at the neck.
  for(let i=0;i<=28;i++){
    const t=i/28,a=t*(2.64+.24*v)*pi,r=.057*(1-.84*t)
    path.push(step(center,d,-r*Math.cos(a),r*Math.sin(a),.009*Math.sin(pi*t)))
    radii.push(.0055-.002*t)
  }
  b.stalk(path,radii,stem,0,5)
  for(let i=0;i<8;i++){
    const t=1.1+.31*i,k=Math.floor(t),p=path[k].clone().lerp(path[k+1],t-k)
    for(const side of [-1,1]){
      const angle=phase+side*(1.44+i*.056),len=.041-.003*i
      blade(b,h,p,angle,len,.009+.019*rng(),.016,frond,i%2?1:0,.009,i*.4,.26,6)
    }
  }
  for(let i=3;i<path.length;i++){
    for(const s of [-1,1]){
      const a=phase+s*(1.51+.27*rng()),p=path[i],len=.019-.00032*i
      blade(b,h,p,a,len,.003,.009,i%3===0?frond:newLeaf,i%3===0?0:1,.004,i,.16,3)
    }
  }
  for(let i=0;i<45;i++){
    const t=.1+rng()*(path.length-1.11),k=Math.floor(t)
    const a=i*golden,p=path[k].clone().lerp(path[k+1],t-k),end=step(p,direction(a),radii[k]+.0028,.006)
    b.thread(p,end,.0029,a+pi*.5,scales,2,-.2,.3,p)
  }
}
