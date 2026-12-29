import {namedProfiles} from './taxonomy.js'
// The dense crops keep a single interleaved buffer and the existing three
// prefixes. Dimensions describe the adult template in local metres.
function grain(label,height,rowSpacing,spacing,rootGap,flex,detail,mid,green,gold,stand){
  return Object.freeze({label,height,rowSpacing,spacing,rootGap,flex,detail,mid,
    earth:0x493a24,green,gold,cereal:true,annual:true,...stand})
}
export const grainProfiles=namedProfiles({
  spelt:grain('Spelt',1.25,.17,.073,.021,.46,2.95,6.45,0x748547,0xbd8b52),
  einkorn:grain('Einkorn',1.07,.16,.069,.018,.48,2.8,6.22,0x829250,0xddb66c),
  emmer:grain('Emmer',1.18,.18,.076,.022,.44,2.88,6.4,0x76804c,0xb87a3e),
  millet:grain('Proso millet',.91,.24,.113,.034,.42,2.74,6.31,0x789641,0xd7ac59,
    {spread:.97,floor:.22,thin:.143}),
  foxtailMillet:grain('Foxtail millet',1.06,.23,.105,.032,.45,2.7,6.42,0x6a8c3d,0xc58b39,
    {spread:.89,floor:.22,thin:.143}),
  triticale:grain('Triticale',1.19,.16,.069,.02,.43,2.9,6.56,0x577c4b,0xc29d58),
  sorghum:grain('Grain sorghum',1.61,.51,.157,.068,.27,3.54,8.35,0x487031,0xa98045,
    {spread:.56,floor:.42,thin:.06,retention:.84})
})

// Distichous spikes. Each species has its own internode count, cross
// section, glume angle, chaff and beard length. The two sides of an ear
// are offset along the rachis, so highlights never form a ladder.
const spikes={
  wheat:{neck:.855,lean:.049,rise:.127,sweep:.042,drop:.018,rows:12,depth:.014,width:.0092,
    length:.026,turn:.65,beard:.025,stem:0xc79546,leaf:0x64933c,hull:0xefbc5e,edge:0xffdf98},
  barley:{neck:.824,lean:.09,rise:.148,sweep:.118,drop:.069,rows:10,depth:.014,width:.0086,
    length:.03,turn:.62,beard:.129,stem:0xd4a35a,leaf:0x7da64a,hull:0xe9b86a,edge:0xf9cf88},
  rye:{neck:1.21,lean:.076,rise:.213,sweep:.103,drop:.054,rows:10,depth:.011,width:.0067,
    length:.029,turn:.53,beard:.053,stem:0xbb9558,leaf:0x48795d,hull:0xd2a361,edge:0xf2d592},
  spelt:{neck:1.14,lean:.084,rise:.202,sweep:.143,drop:.105,rows:8,depth:.014,width:.0084,
    length:.033,turn:.41,beard:.012,stem:0xc79757,leaf:0x789145,hull:0xc7884a,edge:0xe8c283},
  einkorn:{neck:.886,lean:.063,rise:.115,sweep:.035,drop:.014,rows:8,depth:.010,width:.0062,
    length:.022,turn:.21,beard:.08,stem:0xd4a864,leaf:0x7f9b43,hull:0xe5a73b,edge:0xffdb82},
  emmer:{neck:.948,lean:.083,rise:.145,sweep:.07,drop:.025,rows:10,depth:.015,width:.0087,
    length:.028,turn:.31,beard:.109,stem:0xba8d45,leaf:0x758844,hull:0xb87336,edge:0xe8b968},
  triticale:{neck:1.004,lean:.056,rise:.165,sweep:.047,drop:.018,rows:12,depth:.014,width:.0092,
    length:.029,turn:.63,beard:.042,stem:0xbb9856,leaf:0x5d8259,hull:0xcca262,edge:0xedd294}
}

// The upper leaves carry the distant silhouette. Secondary folded blades
// open from the same two straight stem segments as the distance changes.
function culm(b,h,rng,d,height,lean,stem,flag,span,width,broad=false,segments=4){
  const {vec,step,pi}=h
  const root=vec(0,-.008,0),knee=step(root,d,lean*.21,height*.56)
  const head=step(root,d,lean,height),r=broad?1.87:1
  b.stalk([root,knee,head],[.006*r,.0044*r,.0032*r],stem)
  const az=.15+rng()*.83+height*4.11
  const count=broad?7:4,outer=broad?4:2
  for(let i=0;i<count;i++){
    const t=.215+.644*i/(count-1)+.038*rng()
    const base=t<.56?root.clone().lerp(knee,t/.56):knee.clone().lerp(head,(t-.56)/.44)
    const a=pi*i+az+(rng()-.5)*.94
    const l=span*(1-.38*t)*(.88+.21*rng())
    const level=i>=count-outer?0:i===count-outer-1?1:2
    const curve=Math.sin(az+i*2.34)
    const rise=l*(1.17*t-.57+curve*.17),arch=l*(.41-.07*t-.059*curve)
    const rows=level?6:broad?4:i===count-1?3:segments
    b.blade(base,a,l,rise,arch,width*(1-.19*t),flag,level,rows,.026+.36*t,
      level===2||broad&&level===1,(rng()-.48)*1.28)
  }
  return head
}

// Sample the emitted stem directly. Even a very fine branch starts on
// its parent when the coarse centreline is visibly bent.
function spine(points){
  return t=>{
    const f=t*(points.length-1)
    const k=Math.min(points.length-2,Math.max(0,Math.floor(f)))
    return points[k].clone().lerp(points[k+1],f-k)
  }
}

// A glume is a folded shield. The basal shadow lies under its neighbour,
// the keel rolls towards the tip, and the two shoulders have different
// heights. A blade and its beard open about the same joint at the same age.
function glume(b,base,n,tangent,edge,mat,level,spec,size){
  const l=spec.length*size,r=spec.depth*size,w=spec.width*size
  function vertex(t,depth,s,shade){
    const p=base.clone().addScaledVector(tangent,l*t).addScaledVector(n,r*depth).addScaledVector(edge,w*s)
    const normal=n.clone().addScaledVector(edge,s*1.08).addScaledVector(tangent,t*1.18-.64).normalize()
    b.point(p,normal,mat,t,s,shade,base,level,.589)
    return p
  }
  const k=b.mark()
  vertex(.56,1.22,0,1.17)
  vertex(0,.15,0,.32)
  vertex(.28,.65,-.79,.61)
  vertex(.63,.89,-1,.91)
  if(level===2)vertex(.82,.93,-.62,1.03)
  const tip=vertex(1,1.09,0,1.14)
  if(level===2)vertex(.78,.93,.71,1.05)
  vertex(.59,.89,.98,.85)
  vertex(.245,.65,.76,.53)
  b.fan(k,level===2?8:6,level)
  return tip
}

function spike(kind,b,rng,h,variant){
  const {pi,step,vec,direction,across,paint,grain,leaf,awn}=h
  const spec=spikes[kind],barley=kind==='barley',rye=kind==='rye',spelt=kind==='spelt'
  const wheat=kind==='wheat',flat=kind==='emmer'||kind==='einkorn'
  const stem=paint(rye?0x578065:0x7d9940,spec.stem,.35)
  const flag=paint(spec.leaf,spec.stem,.84,leaf)
  const rachis=paint(rye?0x739352:0x9aa74d,spec.stem,.49,grain)
  const hull=paint(rye?0x789958:0xadca61,spec.hull,.62,grain)
  const chaff=paint(rye?0x9bb678:0xc2d67b,spec.edge,.68,grain)
  const beard=paint(flat?0x799247:0x9ba456,kind==='emmer'?0x875634:barley?0xcca362:spec.edge,barley?.53:.44,awn)
  const d=direction(.08+rng()*.58+variant*.26),right=across(d)
  const head=culm(b,h,rng,d,spec.neck,spec.lean*(.89+.24*rng()),stem,flag,
    rye?.327:spelt?.306:.275,rye?.021:barley?.029:.025,false,rye?3:4)
  const sweep=spec.sweep*(.84+.13*variant+.09*rng()),drop=spec.drop*(.87+.116*variant)
  const bow=t=>step(head,d,sweep*(.25*t+.75*t*t),spec.rise*t-drop*t*t,-.008*t*t)
  const axis=[head,bow(.31),bow(.68),bow(1)],at=spine(axis)
  b.stalk(axis,[.0034,spec.depth*.76,spec.depth*.72,.0024],rachis,0,rye||flat?3:4,.387)
  const roll=(rng()-.5)*.88
  for(let i=0;i<spec.rows;i++)for(const s of [-1,1]){
    const t=(i+(s>0?.49:.08)+rng()*.068)/spec.rows
    const base=at(t)
    const tangent=at(t+.098).sub(at(t-.098)).normalize()
    const angle=roll+(i%2?.97:-1)*spec.turn*s+.35*t+.12*(rng()-.5)
    const n=right.clone().multiplyScalar(s).applyAxisAngle(tangent,angle)
    n.addScaledVector(tangent,-n.dot(tangent)).normalize()
    const edge=vec().crossVectors(n,tangent)
    // Keep alternating ranks at the middle tier, covering both sides.
    const level=(i+(s>0?1:0))%(rye?4:3)===0?1:2
    const size=(1-.39*t*t*t)*(.91+rng()*.17)
    const tip=glume(b,base,n,tangent,edge,i%3===0?chaff:hull,level,spec,size)
    if((wheat||spelt)&&i%3!==0||rye&&i%2===0&&level===2)continue
    const length=spec.beard*(.85+.29*rng())
    const end=tip.clone().addScaledVector(tangent,length)
      .addScaledVector(n,length*(.13+.095*rng()))
    if(barley)end.y+=length*(.14+.16*t)
    b.thread(tip,end,barley?.0029:flat?.00265:.0023,Math.atan2(edge.z,edge.x)+.31*s,
      beard,level,.589,level===1?.79:.61,base)
  }
  if(wheat||spelt)return
  // A small number of broad awns carry the sweep of the whole cluster
  // after the individual glumes have folded back into the stem.
  for(let i=0;i<3;i++){
    const a=i*2*pi/3,p=at(.62+.14*i),tip=at(1)
    const q=tip.clone().addScaledVector(tip.clone().sub(p).normalize(),spec.beard*(.72+.1*i))
      .addScaledVector(right,.012*Math.cos(a))
    if(barley)q.y+=.043
    b.thread(p,q,.0042,a+.4,beard,0,.589,.697)
  }
}

// A single shoulder makes a tapered, keeled floret. On the fuller seed
// clusters, two staggered rings soften the silhouette. No internal cards
// or alpha masks. Either profile closes at both ends on the branch axis.
function husk(b,h,base,axis,length,width,phase,skin,lip,tier,joint,birth,shoulder=.48,round=false){
  const n=h.direction(phase)
  if(Math.abs(n.dot(axis))>.96)n.set(0,1,0)
  n.addScaledVector(axis,-axis.dot(n)).normalize()
  const edge=h.vec().crossVectors(n,axis)
  const tip=base.clone().addScaledVector(axis,length)
  const k=b.point(base,axis.clone().negate(),skin,0,0,round?.78:.62,joint,tier,birth)
  b.point(tip,axis,lip,1,0,1.08,joint,tier,birth)
  for(let row=0;row<=(round?1:0);row++)for(let i=0;i<3;i++){
    const a=(2*i+row)*h.pi/3
    const v=n.clone().multiplyScalar(Math.cos(a)).addScaledVector(edge,Math.sin(a))
    const t=round?shoulder+(row?.219:-.236)+.05*Math.cos(phase+a):shoulder
    const p=base.clone().lerp(tip,t).addScaledVector(v,width*(row?.87:1))
    const normal=v.addScaledVector(axis,round?row?.42:-.38:.13).normalize()
    b.point(p,normal,i===1?lip:skin,t,Math.cos(a),(i===1?1.04:.88)+.13*Math.sin(phase*3+a),joint,tier,birth)
    const j=k+2+i,next=k+2+(i+1)%3
    if(row){
      b.triangle(j,next,j+3,tier)
      b.triangle(j+3,next,next+3,tier)
      b.triangle(k+1,next+3,j+3,tier)
    }else{
      b.triangle(k,j,next,tier)
      if(!round)b.triangle(k+1,next,j,tier)
    }
  }
  return tip
}

// Oats send a ladder of airy sprays out from both sides of the stem.
// Proso millet gathers the radiating sprays towards a nodding apex.
function panicle(kind,b,rng,h,variant){
  const {paint,leaf,grain,direction,step,vec}=h
  const oats=kind==='oats'
  const straw=paint(oats?0x71a44a:0x76974b,oats?0xc19751:0xc79a4d,.33)
  const flag=paint(oats?0x649541:0x628c40,oats?0xc19f60:0xc3984a,.83,leaf)
  const hull=paint(oats?0xaac661:0x9ca447,oats?0xe3bb75:0xba8130,.6,grain)
  const huskMat=paint(oats?0xc8d982:0xd1d272,oats?0xffdda3:0xe3b564,.62,grain)
  const d=direction(.51*rng()+.34*variant)
  const head=culm(b,h,rng,d,oats?.784:.746,.047+rng()*.039,straw,flag,
    oats?.258:.331,oats?.028:.041,false,2)
  const drift=.062+.016*variant
  const axis=oats?[head,step(head,d,.021,.135),step(head,d,drift,.254)]:
    [head,step(head,d,.071,.139),step(head,d,.172+.017*variant,.153)]
  const at=spine(axis)
  b.stalk(axis,[.0034,.0024,.0014],straw,0,3,.365)
  const birth=.56
  const count=oats?13:14
  for(let i=0;i<count;i++){
    const t=(i+.28+.41*rng())/count,p=at(t)
    const a=variant*.67+i*2.39996+.49*rng(),dir=direction(a)
    const level=i%4===0?0:i%4===2||i%5===1?1:2
    const len=(oats?.109-.077*t:.092-.052*t)*(.81+.34*rng())
    const end=step(p,dir,len,(oats?.05:.036)-.03*t+.021*rng())
    if(!oats)end.addScaledVector(d,.091-.025*t)
    const size=.96+.14*rng()-.22*t
    const birthLevel=birth+.035*t
    function pendant(v,angle,scale,tier){
      const down=vec(.38*Math.cos(angle),-1,.38*Math.sin(angle))
      if(!oats)down.addScaledVector(d,.47)
      down.normalize()
      const width=(oats?.0078:.009)*scale
      const length=(oats?.044:.041)*scale
      const tip=husk(b,h,v,down,length,width,angle+.57,hull,huskMat,tier,p,birthLevel,oats?.36:.52)
      if(oats&&tier===2){
        // A shorter floret tucked against the hull.
        const side=direction(angle+1.57)
        const offset=v.clone().lerp(tip,.18)
        const second=down.clone().addScaledVector(side,-.55).normalize()
        husk(b,h,offset,second,length*.68,width*.8,angle,huskMat,hull,tier,p,birthLevel)
      }
      if(!oats)for(let j=0;j<3;j++){
        // The seeds sit in a staggered collar about the pendant branch.
        // Keep two distinct pivots when the supporting branch is already
        // extended at field distance.
        const stalk=v.clone().lerp(tip,.16+.23*j)
        const side=direction(angle+j*2.39)
        const axis=down.clone().addScaledVector(side,.97+.4*(j%2)).normalize()
        husk(b,h,stalk,axis,length*(.55-.045*j),width*.91,angle+j,
          j%2?hull:huskMat,hull,2,tier===2?p:stalk,tier===2?birthLevel:.79,.61)
      }
    }
    const turn=p.clone().lerp(end,.58)
    if(level===2){
      turn.y+=oats?.014:.022
      b.thread(p,turn,.0036,a+1.43,straw,level,birthLevel,.79,p)
      b.thread(turn,end,.0029,a+1.16,straw,level,birthLevel,.52,p)
    }else b.thread(p,end,.0042,a+1.46,straw,level,birthLevel,.49,p)
    pendant(end,a+.15,size,level)
    if(i>count-3)continue
    const fork=step(turn,dir,len*.49,.01+.015*rng(),(i%2?.027:-.027)*(1-.5*t))
    if(!oats)fork.addScaledVector(d,.037)
    const tier=Math.max(level,i%4===0?1:2)
    b.thread(turn,fork,.0031,a+.87,straw,tier,birthLevel,.55,p)
    pendant(fork,a+.98,size*.85,tier)
  }
}

// A raised cap on the exposed surface of a seed head. The narrow end
// tucks into the core. Varied rim tints break up the surface in grazing
// light without a second material, texture or fragment operation.
function pocket(b,base,n,axis,edge,length,width,depth,mat,tier,joint,birth,phase){
  const center=base.clone().addScaledVector(n,depth*2.15)
  const tip=center.clone().addScaledVector(n,depth).addScaledVector(axis,length*.19)
  const k=b.point(tip,n,mat,1,0,1.08+.14*Math.sin(phase),joint,tier,birth)
  for(let j=0;j<6;j++){
    const theta=j*Math.PI/3
    const x=Math.cos(theta),y=Math.sin(theta)
    const tint=.66+.12*x+.18*Math.cos(2.42*phase+theta)
    const p=j===3?base:center.clone().addScaledVector(axis,length*x).addScaledVector(edge,width*y)
      .addScaledVector(n,depth*(.18*Math.cos(theta+phase)-.26))
    const norm=n.clone().addScaledVector(axis,x*.91).addScaledVector(edge,y*1.12).normalize()
    b.point(p,norm,mat,.44+.32*x,y,tint,joint,tier,birth)
  }
  b.fan(k,6,tier)
  return tip
}

function foxtail(b,rng,h,variant){
  const {direction,step,paint,grain,leaf,awn,vec}=h
  const stem=paint(0x728a3e,0xb58748,.34),flag=paint(0x598737,0xb58947,.85,leaf)
  const headMat=paint(0x819841,0xa66824,.49,grain)
  const chaff=paint(0xafc261,0xd4a34e,.6,grain)
  const hairs=paint(0xa6b968,0xecc379,.56,awn)
  const d=direction(.2+rng()*.6+.22*variant)
  const neck=culm(b,h,rng,d,.942,.074,stem,flag,.356,.043)
  // The head bends back below its shoulders. A tapered core stays visible
  // through the bristles and keeps the silhouette intact at field scale.
  const arch=.102+.014*Math.sin(variant*2.39)
  const path=Array.from({length:7},(_,i)=>{
    const t=i/6,a=t*Math.PI*.85
    return step(neck,d,.126*(1-Math.cos(a)),arch*Math.sin(a)-.021*variant*t*t,.017*t*t)
  })
  const at=spine(path)
  b.stalk(path,[.005,.021,.027,.028,.026,.021,.007],headMat,0,3,.37)
  for(let i=0;i<58;i++){
    const t=(i+.39+.48*rng())/58,p=at(t),angle=i*2.39996+.23*rng()
    const tangent=at(t+.075).sub(at(t-.075)).normalize()
    const n=vec().crossVectors(tangent,h.across(d)).normalize().applyAxisAngle(tangent,angle)
    const edge=vec().crossVectors(tangent,n)
    const tier=i%5===0?1:2,size=.51+.52*Math.sin(t*h.pi)**.64
    const tip=pocket(b,p,n,tangent,edge,.018*size,.015*size,.0103*size,i%3?chaff:headMat,tier,p,.57,angle)
    const end=tip.clone().addScaledVector(n,.008+.005*rng()).addScaledVector(tangent,.015)
    b.thread(tip,end,.0022,Math.atan2(edge.z,edge.x),hairs,tier,.57,.63,p)
  }
}

function sorghum(b,rng,h,variant){
  const {direction,step,paint,grain,leaf}=h
  const stem=paint(0x648039,0xb48f4b,.29),flag=paint(0x467c32,0xad8849,.83,leaf)
  const hull=paint(0x909a4e,0x883b25,.41,grain),lip=paint(0xb9c66c,0xb35e32,.53,grain)
  const grainTip=paint(0xd3d98c,0xd3874e,.6,grain)
  const d=direction(.24+rng()*.5+.32*variant)
  const neck=culm(b,h,rng,d,1.334,.063,stem,flag,.62,.103,true)
  const path=[neck,step(neck,d,.004,.084),step(neck,d,.013,.185),step(neck,d,.027,.257)]
  b.stalk(path,[.008,.034,.029,.008],hull,0,4,.36)
  const at=spine(path)
  // Broad, rusty grain masses on steep pedicels. Distinct from the
  // pendent millets even after the small upper branchlets disappear.
  for(let i=0;i<28;i++){
    const t=(i+.75*rng())/28,a=i*2.39996+variant*.44+.69*rng(),p=at(t)
    const tier=i%6===0?0:i%6===2?1:2,side=direction(a)
    const r=(.068-.049*t*t)*(.89+.22*rng()),size=(.94+.14*Math.sin(t*h.pi)-.29*t*t)*(.85+.26*rng())
    const base=step(p,side,r*.43,.031-.019*t)
    const axis=side.clone().multiplyScalar(.27-.14*t)
    axis.y=1
    axis.normalize()
    b.thread(p,base,.0067,a+1.4,stem,tier,.563,.81,p)
    const tip=husk(b,h,base,axis,.055*size,.026*size,a+.47,hull,lip,tier,p,.563,.52,true)
    for(let j=0;j<2;j++){
      const branch=base.clone().lerp(tip,.28+.28*j+.11*rng())
      const outward=direction(a+(.86+.38*rng())*(j-.5))
      outward.addScaledVector(axis,-axis.dot(outward)).normalize()
      const edge=h.vec().crossVectors(axis,outward)
      // The near seeds emerge from the visible portion of each cluster
      // once its pedicel is already extended in the coarser model.
      const joint=tier===2?p:branch
      const skin=(i+j)%5===0?grainTip:(i+j)%2?lip:hull
      pocket(b,branch,outward,axis,edge,.016*size,.016*size,.011*size,skin,2,joint,tier===2?.563:.754,a+j)
    }
  }
}

export function grainShape(kind,b,rng,h,variant=0){
  if(kind==='oats'||kind==='millet')panicle(kind,b,rng,h,variant)
  else if(kind==='foxtailMillet')foxtail(b,rng,h,variant)
  else if(kind==='sorghum')sorghum(b,rng,h,variant)
  else if(Object.hasOwn(spikes,kind))spike(kind,b,rng,h,variant)
  else throw new RangeError('Unknown cereal')
}
