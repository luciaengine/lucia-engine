import {fruitHull,closedRings} from './fruit-hull.js'
import {leafGrid,crownTier} from './kitchen-leaf.js'
import {storageBody,fibre} from './kitchen-skin.js'

const {sin,cos,PI:pi}=Math,turn=pi*2,golden=2.39996323

// Hollow leaves read as a tube even when edge-on. Reuse their middle
// three rings for the two distance draws. Only the close view needs
// the extra skin segments on the outside of the bend.
function tubular(b,h,base,angle,mat,reach,rise,bend,radius,sway,tier,birth,compact){
  const d=h.direction(angle),s=h.across(d)
  const at=t=>h.step(base,d,t*reach*(.32+.68*t),t*rise+4*bend*t*(1-t),sway*t*t)
  if(compact){
    b.blade(base,angle,reach,rise,bend,radius*3.47,mat,0,3,birth,false,sway*2)
    return
  }
  const refine=tier===0
  const stations=radius<.005?(refine?[.022,.177,.344,.567,.683,.817,.951]:
    tier===1?[.093,.439,.774,.941]:[.043,.283,.582,.716,.862,.967]):
    refine?[.037,.123,.241,.374,.471,.545,.626,.721,.797,.871,.958]:
    tier===1?[.09,.29,.479,.594,.681,.772,.894,.964]:[.044,.196,.352,.459,.584,.751,.879,.977]
  const sides=tier===1?4:6,tip=at(1)
  const bottom=at(.01).sub(base).normalize().negate(),top=tip.clone().sub(at(.99)).normalize()
  const first=b.point(base,bottom,mat,0,0,.7,base,tier,birth)
  b.point(tip,top,mat,1,0,1.176,base,tier,birth)
  const rings=[],normals=[]
  for(const t of stations){
    const p=at(t),forward=at(t+.002).sub(at(t-.002)).normalize()
    const n=h.vec().crossVectors(s,forward).normalize(),side=h.vec().crossVectors(forward,n)
    const ring=[],faces=[]
    const width=radius*(.798+.269*sin(t*pi)-.494*t**4)
    for(let i=0;i<sides;i++){
      const a=turn*i/sides
      const axis=side.clone().multiplyScalar(cos(a)).addScaledVector(n,sin(a))
      ring.push(p.clone().addScaledVector(axis,width))
      faces.push(axis)
    }
    rings.push(ring)
    normals.push(faces)
  }
  closedRings(b,base,tip,rings,first,tier,refine,(j,i,anchor)=>{
    const t=stations[j]
    b.point(rings[j][i],normals[j][i],mat,t,cos(i*turn/sides),.749+.312*t+.023*cos(i*2.7),
      base,anchor?2:tier,birth,anchor??base)
  })
}

function umbel(b,h,start,angle,height,radius,compact,index){
  const stem=h.paint(0x74a044,0x729537,.287,h.grain)
  const colors=[0x944f98,0xc680c8,0xe4a1d9].map((c,i)=>h.paint(c,[0x945398,0xc26cbd,0xffbbec][i],.643,h.grain))
  const d=h.direction(angle)
  const center=h.step(start,d,.047+.019*sin(index*3.34+angle),height)
  const up=h.vec(0,1,0)
  const clock=.132+index*.024
  b.stalk([start,center],[.0029,.0021],stem,0,compact?3:5,clock,start)
  const base=center.clone().addScaledVector(up,-radius*.805)
  fruitHull(b,h,base,up,radius*1.72,[[.13,radius*.549],[.5,radius*.863],[.846,radius*.514]],
    compact?5:10,colors[1],clock,angle,{joint:start,refine:!compact,ribs:.123,lobes:5})
  if(compact)return
  // Each flower tapers from a dark throat to six points arranged around
  // the head. Alternate layers open at different distances from the eye.
  for(let i=0;i<64;i++){
    const a=angle+i*golden,y=.991-(i/63)*1.891
    const n=h.direction(a).multiplyScalar(Math.sqrt(1-y*y));n.y=y
    const u=h.across(h.direction(a)),v=h.vec().crossVectors(n,u)
    const p=center.clone().addScaledVector(n,radius*.657)
    const tip=center.clone().addScaledVector(n,radius*(1.021+.102*cos(i*2.32+angle)))
    const tier=i%5?2:1,mat=colors[i%3]
    const first=b.point(p,n,mat,0,0,.427,start,tier,clock,p)
    const count=tier===2?12:6
    for(let j=0;j<count;j++){
      const az=turn*j/count+i
      const ray=u.clone().multiplyScalar(cos(az)).addScaledVector(v,sin(az))
      const q=tip.clone().addScaledVector(ray,radius*(j%2?.135:.231))
        .addScaledVector(n,radius*(j%2?-.082:.072))
      const normal=n.clone().addScaledVector(ray,.829).normalize()
      b.point(q,normal,mat,1,0,j%2?.857:1.432,start,tier,clock,p)
    }
    b.fan(first,count,tier)
  }
}

function chives(b,h,rng,phase,variant,compact){
  const greens=[0x3d7a47,0x619537,0x4e8d42].map(c=>h.paint(c,0xa9a746,.655,h.leaf))
  for(let i=0;i<21+variant;i++){
    const a=i*golden+phase,d=h.direction(a)
    const f=.5+.483*sin(1.436*i+phase)
    const base=h.step(h.vec(),d,.037*f,-.005)
    const length=.218+.106*rng()-.05*f
    const reach=.021+.096*f+.018*rng()
    const level=f>.523||i%5===1?0:i%2?1:2
    if(compact&&level)continue
    tubular(b,h,base,a,greens[i%3],reach,length,.022+.05*f,.0036,
      .027*sin(a),level,.14*(1-f),compact)
  }
  for(let j=0;j<2+variant;j++){
    const a=phase+j*golden,p=h.direction(a).multiplyScalar(.026)
    umbel(b,h,p,a,.336+.038*sin(phase+j*1.4),.026+.004*cos(j*2.63),compact,j)
  }
}

function bulb(kind,b,h,variant,phase,compact,underground){
  const leek=kind==='leek',onion=kind==='onion'
  const start=h.vec()
  const white=h.paint(0xe4f0ba,0xfff0cc,.207,h.grain)
  const height=leek?.149:onion?[.077,.071,.084][variant]:.046
  const shoulder=onion?[0xdf933e,0x963c58,0xf1da98][variant]:0xf1e3be
  const scales=h.paint(onion?[0xc48638,0x95415d,0xcabe79][variant]:0xe9dbce,shoulder,.199,h.grain)
  const junction=h.paint(onion?0xba9e4f:0x9fbe6e,0xc7ab61,.235,h.grain)
  const rim=leek?.022:onion?.054:.037
  const neck=leek?.017:onion?.013:.009
  const joint=h.vec(0,height,0)
  const depth=leek?.073:onion?.049:.058
  const tissue=h.paint(leek?0xf4ddae:shoulder,leek?0xf9eed6:shoulder,.16,10)
  const clove=h.paint(0xe5ccbb,0xfbefe0,.16,10)
  const outline=leek?[[.023,.676],[.073,.821],[.201,.906],[.47,.983],[.792,.967],[1,1]]:
    onion?[[.033,.206],[.191,.298],[.382,.628],[.571,.889],[.783,.991],[1,1]]:
    [[.053,.212],[.226,.249],[.449,.437],[.674,.781],[.867,.941],[1,1]]
  const upper=outline.map(([t,w])=>[t,rim*w,t<.215?junction:leek?white:scales])
  const length=leek?[[.047,.973],[.304,.996],[.612,.938],[.782,.797],[.925,.582]]:
    [[.123,.976],[.334,.921],[.583,.784],[.781,.56],[.932,.349]]
  const lower=length.map(([t,w])=>[t,rim*w,tissue])
  const tip=storageBody(b,h,joint,upper,depth,lower,phase,compact,underground,{
    sides:leek?10:24,ribs:leek?.022:onion?.037:.143,lobes:onion?6:8,streak:onion?.116:0
  })
  b.stalk([h.vec(0,height*.776,0),joint],[neck*1.28,neck*.91],junction,0,compact?4:7)
  if(!compact&&onion){
    // Outer scales split along their length and dry around the neck.
    const papery=h.paint(0xc59758,0xc09353,.613)
    for(let j=0;j<5;j++){
      const a=phase+j*golden,p=h.step(joint,h.direction(a),.011,-.011)
      b.blade(p,a,.018+.022*cos(j)**2,.014+.017*sin(j+phase),.012,.013,papery,2,4,-.2,true,.811)
    }
  }
  if(underground){
    if(!compact&&!onion&&!leek){
      // A clove starts inside the basal plate before tapering up to the neck.
      for(let i=0;i<8;i++){
        const d=h.direction(phase+i*turn/8)
        const p=h.step(tip,d,.013,.003)
        const axis=h.vec(d.x*.32,1,d.z*.32).normalize()
        fruitHull(b,h,p,axis,.064+.008*sin(i*3),[[.174,.011],[.457,.017],[.72,.013],[.896,.006]],
          7,clove,-.2,i,{joint:start,level:2,ribs:.078,lobes:3})
      }
    }
    const root=h.paint(0xdac392,0xcdaa6d,.207,10)
    for(let i=0;i<(compact?5:19);i++){
      const a=i*golden+phase,d=h.direction(a),size=leek?1.54:1
      const p=h.step(tip,d,.006+.004*sin(a),depth*.118)
      const reach=.029+.024*cos(i*4.3)
      const length=(.072+.039*cos(i*2.08))*size
      if(compact)b.thread(p,h.step(p,d,reach,-length,.006),.003,a+pi*.5,root,0,-.2,.43,start)
      else fibre(b,h,p,a,reach,length,.00133,root,i%3===0?1:2,start)
    }
  }
  return joint
}

function scape(b,h,base,phase,compact){
  const stem=h.paint(0x699043,0xa6a951,.39)
  const bract=h.paint(0xb7bd8a,0xd4c59b,.482)
  const d=h.direction(phase),r=.067
  const bend=h.step(base,d,.025,.521)
  const path=[base,bend],radii=[.005,.0046]
  const count=compact?7:15
  for(let j=1;j<=count;j++){
    const t=j/count,a=t*turn*1.18
    path.push(h.step(bend,d,r*(1-cos(a))-.086*t,r*sin(a)+.11*t,.046*t))
    radii.push(.00461-.0016*t)
  }
  b.stalk(path,radii,stem,0,compact?3:4,-.2)
  const tip=path.at(-1),axis=tip.clone().sub(path.at(-2)).normalize()
  fruitHull(b,h,tip,axis,.068,[[.139,.008],[.281,.0124],[.59,.004]],compact?4:8,
    bract,.246,phase,{refine:!compact,lobes:3,ribs:.137,bend:.008})
}

// Leek and garlic have two ranks of folded leaves. A single blade
// narrows round the shaft at its base and opens into a blue-green fan.
function strap(b,h,joint,angle,rank,mat,leek,level,birth,compact,scale,tilt){
  const n=compact?5:level===1?10:16,cols=compact?2:level===1?3:5
  const d=h.direction(angle),s=h.across(d)
  const base=h.vec(0,joint.y*(.571+.364*rank),0)
  const offset=(leek?.018:.009)*(1-.479*rank)
  const reach=(leek?.261:.223)*(1-.771*rank)*scale
  const rise=(leek?.148+.411*rank:.129+.484*rank)*scale
  const arch=(leek?.173:.153)-.086*rank
  const width=(leek?.032:.015)*(1-.172*rank)
  const white=h.paint(leek?0xbad487:0xa7ba71,0xd3ca84,.53,h.leaf)
  const pale=h.paint(leek?0x79a46e:0x83a261,0xb7bf6a,.597,h.leaf)
  const points=[]
  for(let j=0;j<=n;j++){
    const t=j/n,lift=sin(pi*t)
    const p=h.step(base,d,offset+reach*t*(.093+.907*t),
      rise*t+4*t*(1-t)*arch,.138*tilt*t*t)
    const slope=rise+4*arch*(1-2*t)
    const normal=h.vec(-slope*d.x,reach*(.093+1.814*t),-slope*d.z).normalize()
    const turn=t*(tilt*1.153+.25*sin(4*t+angle))
    const side=s.clone().multiplyScalar(cos(turn)).addScaledVector(normal,sin(turn))
    const up=normal.multiplyScalar(cos(turn)).addScaledVector(s,-sin(turn))
    const span=width*(.58*(1-t)+.737*lift**.644+.029*t)
    const tone=t<.138?white:t<.234?pale:mat
    for(let i=0;i<cols;i++){
      const ax=i*2/(cols-1)-1
      const fold=(.72-.457*t)*Math.abs(ax)+.126*sin(11*t+angle+ax)*lift*ax
      const pos=p.clone().addScaledVector(side,span*ax).addScaledVector(up,span*fold)
      const face=up.clone().addScaledVector(side,-ax*(.798-.426*t)).normalize()
      points.push({pos,face,t,s:ax,light:.781+.174*t+.118*ax*ax+.107*lift,tone})
    }
  }
  leafGrid(b,mat,n,cols,points,base,level,birth,compact)
}

export function allium(kind,b,rng,h,variant,compact,underground){
  const phase=rng()*turn
  if(kind==='chives')return chives(b,h,rng,phase,variant,compact)
  const base=bulb(kind,b,h,variant,phase,compact,underground)
  const onion=kind==='onion',leek=kind==='leek'
  const leaves=(leek?[0x356e65,0x437e74,0x6a985f]:onion?[0x3a8170,0x568b62,0x619562]:
    [0x498456,0x62974e,0x759d4b]).map(c=>h.paint(c,0xb7a552,.63,h.leaf))
  const n=(leek?11:9)+variant
  for(let i=0;i<n;i++){
    const rank=i/(n-1),side=i%2?pi:0
    const a=phase+(onion?i*golden:side+.237*sin(i*golden+phase))+.197*(rng()-.5)
    const d=h.direction(a),u=.943+.121*rng(),v=(rng()-.5)
    const mat=leaves[Math.min(2,Math.floor(rank*2.61))]
    const level=crownTier(i,n)
    if(compact&&level)continue
    const birth=.02+.226*rank
    if(onion){
      const p=h.step(base,d,.009*(1-rank),-.005)
      tubular(b,h,p,a,mat,(.194-.146*rank)*u,(.073+.349*rank)*u,.133-.097*rank,.0091+.0014*sin(a),
        .119*v,level,birth,compact)
    }else{
      strap(b,h,base,a,rank,mat,leek,level,birth,compact,u,v)
    }
  }
  if(kind==='garlic'&&variant!==2)scape(b,h,base,phase+1.31,compact)
}
