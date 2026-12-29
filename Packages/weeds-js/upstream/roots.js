// Root crops use the same point-and-organ contract as field plants. Each
// level adds a few authored organs to the rooted silhouette without changing it.
// The outer leaves persist in every view. Spend their limited budget
// on a curved outline with a single vertex at each end.
function broadLeaf(b,h,base,angle,length,rise,bow,width,mat,level,birth,curl,beet=false){
  const {vec,direction,across,step,pi}=h
  const forward=direction(angle),right=across(forward)
  const coarse=beet?!level:level<2
  const phase=angle*3.1+curl*4.7
  const twist=.196*Math.sin(phase)+.52*curl
  const cup=(beet?.31:-.267)+.088*Math.cos(phase)
  const skew=.057*Math.sin(angle*5.1)
  const span=coarse?(beet?.968:level?1.04:.943):1
  const lateral=vec(),face=vec(),normal=vec(),q=vec()
  let p,w,s
  function section(t){
    s=Math.sin(pi*t)
    const dx=length*(.63+.74*t),dy=rise+bow*pi*Math.cos(pi*t)
    const up=vec(-dy*forward.x,dx,-dy*forward.z).normalize()
    const roll=twist*(t-.25)+curl*Math.sin(angle+t*3.1)*(beet||coarse?1:.72)
    lateral.copy(right).multiplyScalar(Math.cos(roll)).addScaledVector(up,Math.sin(roll))
    face.copy(up).multiplyScalar(Math.cos(roll)).addScaledVector(right,-Math.sin(roll))
    const offset=length*(.321*curl*t*s+1.63*skew*t*t)
    p=step(base,forward,length*(.63*t+.37*t*t),rise*t+bow*s,offset)
    const spread=beet?Math.sin(pi*t-.35*s):s
    w=width*.5*span*(.07+.96*spread**.58)*(beet?1:1+.16*t)
  }
  function point(t,side){
    const edge=Math.abs(side)
    const wave=s*(.68*Math.sin(17*t+1.6*side+phase)+.32*Math.sin(29*t+phase-side))
    const ripple=(beet?.164:.11)*wave
    const fold=cup*s+ripple+(coarse?.103*Math.cos(phase+t*8)*side:0)
    const reach=side*(1+skew*side+.113*wave)
    q.copy(p).addScaledVector(lateral,w*reach).addScaledVector(face,w*fold*edge*edge)
      .addScaledVector(forward,edge*w*s*(coarse?.105*(side*Math.cos(phase)-wave):.02*side*Math.cos(phase)))
    normal.copy(face).addScaledVector(lateral,-2*side*fold).normalize()
    const light=(beet?.81:.86)+.21*t+.105*(1-edge)+.067*wave
    return b.point(q,normal,mat,t,side,light,base,level,birth)
  }
  const ridge=t=>{section(t);return point(t,0)}
  const start=ridge(0)
  if(coarse&&(beet||level)){
    // The stalk and tip are shared. Extra ribs push the blade up
    // between the two shoulders instead of raising the whole leaf.
    function pair(t){
      section(t)
      return [point(t,-1),point(t,1)]
    }
    const a=pair(beet?.24:.275)
    const first=ridge(beet?.327:.483)
    const middle=beet?pair(.527):null
    const last=beet?ridge(.69):first
    const z=pair(beet?.784:.71)
    const tip=ridge(1)
    for(let i=0;i<2;i++){
      const triangle=(u,v,w)=>i?b.triangle(u,v,w,level):b.triangle(u,w,v,level)
      triangle(start,a[i],first)
      if(beet){
        triangle(first,a[i],middle[i])
        triangle(first,middle[i],last)
        triangle(last,middle[i],z[i])
      }else triangle(first,a[i],z[i])
      triangle(last,z[i],tip)
    }
    return
  }
  // Inner beet leaves have room for a turned lip on both sides.
  const steps=coarse?3:beet?(level===2?12:7):length<.08?5:6
  const count=coarse?2:beet?5:3
  let row
  for(let i=1;i<steps;i++){
    const t=coarse?(i===1?.277:.694):i/steps
    section(t)
    for(let k=0;k<count;k++){
      const index=point(t,2*k/(count-1)-1)
      if(!k)row=index
      if(i===1&&k)b.triangle(start,index,index-1,level)
    }
    if(i>1)b.strip(row,count,level)
  }
  const tip=ridge(1)
  for(let j=0;j<count-1;j++)b.triangle(row+j,row+j+1,tip,level)
}

function potato(b,rng,h,variant){
  const {vec,direction,across,step,paint,leaf,grain,flower,pod,turn}=h
  const palettes=[
    {flower:0xf0ebdc,flowerRipe:0xc9bca9},
    {flower:0xd9c8ea,flowerRipe:0x9e8eaa},
    {flower:0xf2e5d7,flowerRipe:0xc9a883}
  ]
  const colors=palettes[((variant%3)+3)%3]
  const stem=paint(0x4a7940,0x927947,.43)
  const leafMat=paint(0x548643,0x96814b,.82,leaf)
  const leafLight=paint(0x77a24c,0xb09a5a,.76,leaf)
  const bloomMat=paint(colors.flower,colors.flowerRipe,.91,flower)
  const bloomLight=paint(variant===1?0xf0e3fa:0xffffff,colors.flowerRipe,.9,flower)
  const anther=paint(0xe8c24d,0xb48036,.27,flower)
  const crownMat=paint(0x788b4d,0x887249,.36,grain)
  const berryMat=paint(0x80a34b,0x72583b,.22,pod)
  const root=vec(0,0,0),stems=[],leaves=[],heads=[]
  const angles=[]
  for(let i=0;i<4;i++)angles.push(i*turn/4+.13*Math.sin(i*2.4)+(rng()-.5)*.12)

  function makeStem(i,level){
    const angle=angles[i],d=direction(angle),offset=.014+.01*(i%3),height=[.604,.626,.586,.572][i]
    const knee=step(root,d,offset+.041,.194+.018*(i%2),.016*Math.sin(i+variant))
    const tip=step(root,d,offset+.087+.018*(i%2),height,-.013*Math.cos(i-variant))
    b.stalk([root,knee,tip],[.0075,.0051,.0027],stem,level,3,.015,root,root)
    const item={i,angle,d,root,knee,tip,level,height}
    item.at=t=>t<.42?root.clone().lerp(knee,t/.42):knee.clone().lerp(tip,(t-.42)/.58)
    stems.push(item)
    return item
  }
  function leafBase(spec){return spec.stem.at(spec.t)}
  function makeCompoundLeaf(spec,level){
    const parent=leafBase(spec),angle=spec.angle,d=direction(angle)
    const start=parent,mark=b.mark()
    const span=.206+.026*(spec.id%3),rise=.056+.026*(spec.id%2)-.078*(1-spec.t)
    const end=step(start,d,span,rise)
    const birth=.025+.075*spec.t
    b.thread(start,end,.0055,angle+Math.PI*.5,leafMat,level,birth,.24,parent,parent)
    const at=t=>step(start,d,span*t,rise*t)
    function leaflet(t,side,terminal,detailLevel){
      const p=at(t),azimuth=terminal?angle:angle+side*(.91+.06*Math.sin(spec.id+t*4))
      const size=terminal?.135:.116+.019*t
      const width=terminal?.114:.092+.023*t
      const lean=(terminal?-.082:-.054+.042*t)+.049*spec.t+.018*Math.sin(angle*5+side)
      broadLeaf(b,h,p,azimuth,size,lean,.028+.013*rng(),width,spec.id%3===0?leafLight:leafMat,
        detailLevel,birth,(rng()-.5)*.82)
    }
    for(const side of [-1,1])leaflet(.53,side,false,level)
    leaflet(.94,0,true,level)
    // Only the leaflets born with the stalk share its collapse point.
    b.attach(mark,level,spec.stem.level===level?root:parent)
    const meta={...spec,base:start,angle,span,rise,birth,at,leaflet,level}
    leaves.push(meta)
    return meta
  }
  function bloom(center,angle,radius,level,birth,anchor,detail){
    const n=vec(Math.cos(angle)*.50,.86,Math.sin(angle)*.50).normalize()
    const u=across(direction(angle)),v=vec().crossVectors(n,u).normalize()
    const radial=a=>u.clone().multiplyScalar(Math.cos(a)).addScaledVector(v,Math.sin(a))
    const head={center,angle,radius,n,u,v,radial,birth,anchor,level}
    for(let i=0;i<5;i++){
      const a=i*turn/5+.14*(variant%2),dir=radial(a)
      b.petal(center,dir,n,radius*(.94+.08*Math.sin(i*2.1)),i%2?bloomMat:bloomLight,
        level,birth,anchor,level<2)
      if(detail===2){
        const inner=center.clone().addScaledVector(n,.005)
        b.petal(inner,dir,n,radius*.43,i%2?bloomLight:bloomMat,2,birth,anchor,false)
      }
    }
    const gold=center.clone().addScaledVector(n,.004)
    const core=b.point(gold,n,anther,.76,0,1.28,center,level,birth,anchor)
    for(let i=0;i<5;i++){
      const a=i*turn/5+.37,tip=gold.clone().addScaledVector(radial(a),radius*.255).addScaledVector(n,.002)
      b.point(tip,n.clone().addScaledVector(radial(a),.34).normalize(),anther,.88,0,1.11,center,level,birth,anchor)
    }
    b.fan(core,5,level)
    b.heart(center.clone().addScaledVector(n,-.003),u,v,n,radius*.22,crownMat,level,birth,anchor)
    heads.push(head)
    return head
  }
  function addBerry(head,index,level){
    const a=head.angle+(index%2?1:-1)*(.46+.12*index),d=direction(a)
    const center=head.center.clone().addScaledVector(d,.014+.005*(index%2)).addScaledVector(head.n,-.012)
    b.thread(head.center,center,.0026,a+.76,stem,level,head.birth,.48,head.center,head.anchor)
    const path=[center.clone().addScaledVector(head.n,-.007),center,center.clone().addScaledVector(head.n,.007)]
    b.stalk(path,[.0015,.0063,.0015],berryMat,level,4,head.birth,center,head.anchor)
  }

  // Two arching stems and four compound leaves carry the distant silhouette.
  makeStem(0,0);makeStem(1,0)
  const specs=[
    {id:0,stem:stems[0],t:.359,angle:angles[0]+Math.PI*1.04},
    {id:1,stem:stems[0],t:.86,angle:angles[0]-Math.PI*.13},
    {id:2,stem:stems[1],t:.82,angle:angles[1]+.04},
    {id:6,stem:stems[1],t:.564,angle:angles[1]+Math.PI*.94}
  ]
  for(const spec of specs)makeCompoundLeaf(spec,0)
  const farCenter=step(stems[0].tip,direction(stems[0].angle+.28),.018,.006)
  b.thread(stems[0].tip,farCenter,.004,angles[0]+1.85,stem,0,.22,.71)
  bloom(farCenter,stems[0].angle+.42,.030,0,.41,farCenter,0)

  // Middle detail fills the compound blades and opens two flowering heads.
  const third=makeStem(2,1)
  for(const leafMeta of leaves.filter(item=>item.level===0)){
    for(const t of [.22,.77])for(const side of [-1,1])leafMeta.leaflet(t,side,false,1)
  }
  for(const [id,stemIndex,t,delta] of [[3,2,.76,-.64],[4,1,.318,1.08],[7,2,.478,2.32],
    [10,0,.487,-1.23],[11,2,.249,.09]]){
    makeCompoundLeaf({id,stem:stemIndex===2?third:stems[stemIndex],t,angle:angles[stemIndex]+delta},1)
  }
  const middleCenters=[
    step(stems[0].at(.82),direction(stems[0].angle+1.63),.025,.006),
    step(third.tip,direction(third.angle-1.42),.023,.008)
  ]
  for(let i=0;i<middleCenters.length;i++){
    const support=i?third.tip:stems[0].at(.82)
    b.thread(support,middleCenters[i],.004,angles[i]+.37,stem,1,.24,.77)
    bloom(middleCenters[i],stems[i===0?0:2].angle+(i?-.95:1.04),.028,1,.44+.07*i,middleCenters[i],1)
  }
  for(const head of heads)addBerry(head,0,1)

  // Close plants expose the remaining leaflet pairs, pollen cups and a second
  // small berry on each inflorescence. Fruit shares its flower's attachment.
  for(const leafMeta of leaves)if(leafMeta.level===1){
    for(const t of [.21,.78])for(const side of [-1,1])leafMeta.leaflet(t,side,false,2)
  }
  const fourth=makeStem(3,2)
  makeCompoundLeaf({id:12,stem:fourth,t:.256,angle:angles[3]+.042},2)
  makeCompoundLeaf({id:5,stem:fourth,t:.55,angle:angles[3]+Math.PI*.66},2)
  makeCompoundLeaf({id:8,stem:fourth,t:.84,angle:angles[3]+.36},2)
  makeCompoundLeaf({id:9,stem:third,t:.88,angle:angles[2]+.63},2)
  // Young leaves close the two shoots without a flower cluster. The
  // last shoot emerges in this same tier and folds all the way to soil.
  for(const stem of [stems[1],fourth]){
    const mark=b.mark()
    for(const side of [-1,1]){
      broadLeaf(b,h,stem.tip,stem.angle+side*1.43,.052+.006*side,.021,.015,.037,
        leafLight,2,.158,side*.37)
    }
    b.attach(mark,2,stem.level===2?root:stem.tip)
  }
  for(const head of heads){
    for(let i=0;i<5;i++){
      const a=i*turn/5+.2,dir=head.radial(a)
      b.petal(head.center.clone().addScaledVector(head.n,.009),dir,head.n,
        head.radius*.56,i%2?bloomLight:bloomMat,2,head.birth,head.anchor,false)
    }
    const gold=head.center.clone().addScaledVector(head.n,.012)
    const core=b.point(gold,head.n,anther,.92,0,1.25,head.center,2,head.birth,head.anchor)
    for(let i=0;i<5;i++){
      const tip=gold.clone().addScaledVector(head.radial(i*turn/5),head.radius*.22)
      b.point(tip,head.n.clone().addScaledVector(head.radial(i*turn/5),.3).normalize(),
        anther,.96,0,1.18,head.center,2,head.birth,head.anchor)
    }
    b.fan(core,5,2)
    addBerry(head,1,2)
  }
}

function beet(b,rng,h,variant){
  const {vec,direction,across,step,paint,leaf,grain,turn,pi}=h
  const stem=paint(0x6c8246,0xa18a58,.32)
  const foliage=[
    paint(0x4b793d,0x9a8b5a,.78,leaf),
    paint(0x5b8948,0xb0a16c,.76,leaf),
    paint(0x416d39,0x8e8558,.82,leaf)
  ]
  const neck=paint(0x9aa56a,0xa48d68,.34,grain)
  const root=vec(0,-.008,0)
  const rotation=.23+variant*.19+(rng()-.5)*.26
  // Five broad spoon-like outside leaves close the row. Inner leaves
  // gradually stand more upright, with scalloped lips and a pale midrib.
  b.stalk([root,vec(0,.043,0)],[.044,.026],neck,0,5,.01)
  for(let i=0;i<14;i++){
    const level=i<5?0:i<9?1:2
    const a=rotation+i*2.39996323+.3*(rng()-.5),d=direction(a)
    const t=i===3?1:(i%4)*.23
    const base=level===0?vec(0,.041,0):step(root,d,.016+rng()*.022,.051+.027*rng())
    const arch=.147-.049*t+.036*rng()
    const rise=.07+.331*t
    const size=.337-.19*t+(rng()-.5)*.054
    const width=.238-.077*t+.028*rng()
    const birth=.01+.018*i
    const mark=b.mark()
    if(level>0)b.stalk([root,base],[.008,.005],stem,level,3,birth)
    broadLeaf(b,h,base,a,size,rise,arch,width,foliage[i%3],level,birth,(rng()-.5)*.64,true)
    b.attach(mark,level,root)
  }
}

export function rootCropShape(kind,b,rng,helpers,variant=0){
  if(kind==='potato')return potato(b,rng,helpers,variant)
  if(kind==='beet')return beet(b,rng,helpers,variant)
  throw new RangeError(`Unknown root crop: ${kind}`)
}
