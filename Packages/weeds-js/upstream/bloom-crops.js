// Compact geometry for two classic flowering crops. These templates keep
// their long stems and flower-to-seed heads in the first silhouette prefix;
// denser leaves and branching arrive only as the camera gets closer.

const TAU=Math.PI*2

function roundPod(b,center,r,mat,level,birth,anchor,h,phase=0){
  const {vec,direction}=h
  const up=vec(0,1,0),side=direction(phase),front=vec().crossVectors(up,side).normalize()
  const top=center.clone().addScaledVector(up,r*.72)
  const bottom=center.clone().addScaledVector(up,-r*.76)
  const ring=[]
  for(let i=0;i<4;i++){
    const a=phase+i*TAU/4,radial=side.clone().multiplyScalar(Math.cos(a))
      .addScaledVector(front,Math.sin(a))
    ring.push(center.clone().addScaledVector(radial,r*.74).addScaledVector(up,r*.015))
  }
  const ids=[b.point(top,up,mat,.84,0,1.12,anchor,level,birth,anchor)]
  for(let i=0;i<4;i++){
    const a=phase+i*TAU/4,radial=side.clone().multiplyScalar(Math.cos(a))
      .addScaledVector(front,Math.sin(a))
    ids.push(b.point(ring[i],radial.clone().multiplyScalar(.92).addScaledVector(up,.16).normalize(),
      mat,.54+i*.05,Math.cos(a),.91,anchor,level,birth,anchor))
  }
  ids.push(b.point(bottom,up.clone().negate(),mat,.15,0,.66,anchor,level,birth,anchor))
  for(let i=0;i<4;i++){
    const j=(i+1)%4
    b.triangle(ids[0],ids[j+1],ids[i+1],level)
    b.triangle(ids[5],ids[i+1],ids[j+1],level)
  }
}

function flaxHead(b,center,level,birth,anchor,size,materials,rng,h){
  const {vec,direction,across,pi}=h
  const phase=rng()*TAU
  const up=direction(phase).multiplyScalar(.20+.29*rng())
  up.y=1
  up.normalize()
  const x=across(direction(phase)),y=vec().crossVectors(up,x),petalRadius=.0248*size
  for(let i=0;i<5;i++){
    const a=phase+i*TAU/5+(rng()-.5)*.11
    const d=x.clone().multiplyScalar(Math.cos(a)).addScaledVector(y,Math.sin(a)).addScaledVector(up,.16).normalize()
    b.petal(center,d,up,petalRadius*(.94+.12*rng()),materials.petals[i%2],
      level,birth,anchor,true)
  }
  b.heart(center,x,y,up,.0056*size,materials.center,level,birth,anchor)
  roundPod(b,center,.0108*size,materials.pod,level,birth+.08,anchor,h,phase+pi*.1)
}

function flax(b,rng,h,variant){
  const {vec,direction,step,paint,leaf}=h
  const stem=paint(0x5f8051,0x977448,.26)
  const blade=paint(0x668759,0x9b7745,.79,leaf)
  const pod=paint(0x799751,0x79502c,.35,4)
  const petals=[
    paint(0x648bf1,0xb7a6ce,.88,3),
    paint(0x8ebafe,0xd0bad5,.93,3)
  ]
  const center=paint(0xf0ebd7,0xd8c58f,.72,3)
  const root=vec(0,-.01,0),form=variant%3,heading=rng()*TAU
  const lean=(rng()-.5)*.042,sideLean=(rng()-.5)*.03
  const d=direction(heading)
  const at=t=>step(root,d,lean*t+sideLean*Math.sin(Math.PI*t),.82*t)
  const foot=at(0),middle=at(.46),top=at(1)
  b.stalk([foot,middle,top],[.0047,.0030,.00165],stem,0,3,-.08,foot,foot)

  const leaves=[.51,.71]
  for(let i=0;i<leaves.length;i++){
    const t=leaves[i],p=at(t),az=heading+(i%2?Math.PI:0)+.72+(rng()-.5)*.34
    b.blade(p,az,.118+.018*rng(),.025+.021*rng(),.028,.0185+.002*rng(),blade,
      0,2,.07+i*.15,false,(rng()-.5)*.32,false)
  }

  // The first blue flower and round capsule occupy exactly the same head.
  // CropMaterial uses their shared anchor to trade petals for the ripe pod.
  flaxHead(b,top,0,.43,top,1,{petals,center,pod},rng,h)

  // Two lateral heads widen the middle prefix without hiding the fine main
  // stems. Each attached flower and capsule keeps its own shared head point.
  for(let i=0;i<2;i++){
    const t=.72+.108*i,p=at(t),az=heading+(i===0?-1:1)*(.85+.12*rng())
    const lateral=direction(az),tip=step(p,lateral,.085+.025*rng(),.096+.038*rng())
    b.stalk([p,tip],[.0021,.00095],stem,1,3,.24+i*.04,p,p)
    const leafBase=p.clone().lerp(tip,.47)
    for(let s=0;s<2;s++){
      const a=az+(s?Math.PI:-Math.PI*.42)+(rng()-.5)*.18
      b.blade(leafBase,a,.098+.018*rng(),.014+.022*rng(),.022,.016,blade,1,3,
        .18+i*.06,false,(rng()-.5)*.28,false)
    }
    flaxHead(b,tip,1,.40+i*.035,tip,.84,{petals,center,pod},rng,h)
  }

  // Mature plants add four fine upper shoots, small leaves and additional
  // shared blossom/capsule heads. The narrow, sparse flax habit stays clear.
  for(let i=0;i<4;i++){
    const t=.51+i*.098,p=at(t),az=heading+i*2.39996+(form-1)*.11+(rng()-.5)*.28
    const lateral=direction(az),tip=step(p,lateral,.095+.04*rng(),.082+.055*rng())
    b.stalk([p,tip],[.0018,.00072],stem,2,3,.32+i*.035,p,p)
    const leafBase=p.clone().lerp(tip,.48)
    for(const s of [-1,1]){
      const a=az+s*(.94+.15*rng())
      b.blade(leafBase,a,.097+.016*rng(),.018+.018*rng(),.025,.016,blade,2,4,
        .22+i*.035,true,(rng()-.5)*.28,false)
    }
    flaxHead(b,tip,2,.48+i*.025,tip,.72,{petals,center,pod},rng,h)
  }
}

function angularSeed(b,center,r,mat,level,birth,anchor,h,phase=0){
  const {vec,direction}=h
  const up=vec(0,1,0),side=direction(phase),front=vec().crossVectors(up,side).normalize()
  const top=center.clone().addScaledVector(up,r*1.12)
  const bottom=center.clone().addScaledVector(up,-r*.88)
  const ids=[b.point(top,up,mat,.9,0,1.12,center,level,birth,anchor)]
  for(let i=0;i<3;i++){
    const a=phase+i*TAU/3,radial=side.clone().multiplyScalar(Math.cos(a))
      .addScaledVector(front,Math.sin(a))
    ids.push(b.point(center.clone().addScaledVector(radial,r).addScaledVector(up,-r*.02),
      radial.clone().multiplyScalar(.88).addScaledVector(up,.24).normalize(),mat,.53+i*.06,
      Math.cos(a),.9,center,level,birth,anchor))
  }
  ids.push(b.point(bottom,up.clone().negate(),mat,.1,0,.62,center,level,birth,anchor))
  for(let i=0;i<3;i++){
    const j=(i+1)%3
    b.triangle(ids[0],ids[j+1],ids[i+1],level)
    b.triangle(ids[4],ids[i+1],ids[j+1],level)
  }
}

// A flowering spray and its triangular nut share the same node. The
// coloured stalklets use the flower's pivot and age, so there is no
// detached cap while a cluster opens or gives way to the seed.
function buckHead(b,center,level,birth,anchor,size,materials,rng,h){
  const {vec,direction,across}=h
  const phase=rng()*TAU
  function floret(i,tier){
    const a=phase+i*2.39996323
    const d=direction(a)
    const root=tier===level?anchor:center
    const bud=level<2&&i===1
    const radius=(.018+.003*rng())*size*(bud?.56:i>2?.77:i?.94:1.04)
    const n=d.clone().multiplyScalar(i===0?.37:i>2?.66:1.03)
    n.y=.94;n.normalize()
    const x=across(d),y=vec().crossVectors(n,x)
    const p=center.clone().addScaledVector(d,radius*(bud?1.74:i>2?1.46:i?1.17:0))
    p.y+=radius*(i>2?1.57:i?.54:0)
    if(i)b.thread(center,p,.0041,a+1.39,materials.throat,tier,birth,.69,center,root)
    const sides=bud?5:tier===2&&(i===0||i>2)?15:10
    const k=b.point(p,n,bud?materials.throat:materials.pollen,0,0,.82,center,tier,birth,root)
    for(let v=0;v<sides;v++){
      const angle=TAU*v/sides+phase
      const ray=x.clone().multiplyScalar(Math.cos(angle)).addScaledVector(y,Math.sin(angle))
      const inner=!bud&&v%(sides/5)===0
      const length=inner?.57:1+.089*Math.sin(angle*2)
      const q=p.clone().addScaledVector(ray,radius*length).addScaledVector(n,radius*(bud?.95:inner?.14:.43+.15*Math.cos(angle*2)))
      b.point(q,n.clone().addScaledVector(ray,inner?-.72:-.2).normalize(),
        materials.petals[(i+(inner?1:0))%2],1,0,inner?.73:.97,center,tier,birth,root)
    }
    b.fan(k,sides,tier)
  }
  // Keep the open crown and a small furled bud from a distance. Fill
  // out the rest of the spray only when petals span several pixels.
  const count=level<2?5:3
  for(let i=0;i<count;i++)floret(i,i<2?level:2)
  angularSeed(b,center,.0091*size,materials.seed,level,birth+.057,anchor,h,phase)
}

// Arrowhead shoulders sweep back past the petiole. Both sides are folded
// around a shallow midrib and resolve to a single tip even at field scale.
function buckLeaf(b,base,azimuth,span,rise,width,mat,level,birth,h,anchor=base){
  const {vec,direction,across,step,pi}=h
  const d=direction(azimuth),n=across(d),fine=level===2
  const roll=.28*Math.cos(azimuth*2.1)
  const arch=.026+.011*Math.sin(azimuth*3.1)
  function point(t,s){
    const reach=span*t
    const r=width*.5*s
    const slope=rise+arch*pi*Math.cos(pi*t)
    const up=vec(-slope*d.x,span,-slope*d.z).normalize()
    const p=step(base,d,reach,rise*t+arch*Math.sin(pi*t)+r*roll,
      r+.009*Math.sin(pi*t+azimuth)*t)
    p.addScaledVector(up,-Math.abs(r)*(.19+.067*Math.sin(azimuth+7*t+s)))
    const face=up.addScaledVector(n,.29*s-roll).normalize()
    return b.point(p,face,mat,Math.max(0,t),s,.79+.23*t+.16*(1-Math.abs(s)),base,level,birth,anchor)
  }
  const root=point(0,0),low=point(.258,0),high=fine?point(.627,0):low,tip=point(1,0)
  for(const s of [-1,1]){
    const face=(a,b1,c)=>s>0?b.triangle(a,b1,c,level):b.triangle(a,c,b1,level)
    const heel=fine?point(-.061,.36*s):root
    const shoulder=point(-.112+.031*Math.sin(azimuth+s),.58*s)
    const edge=point(.183,s)
    if(fine)face(root,heel,low)
    face(heel,shoulder,low)
    face(shoulder,edge,low)
    if(fine){
      const mid=point(.47,.68*s),nose=point(.788,.29*s)
      face(edge,mid,low)
      face(mid,high,low)
      face(mid,nose,high)
      face(nose,tip,high)
    }else face(edge,tip,low)
  }
}

function buckwheat(b,rng,h,variant){
  const {vec,direction,step,paint,leaf}=h
  const stem=paint(0x914e40,0x953e31,.31)
  const leafMat=paint(0x54803b,0x987040,.84,leaf)
  const materials={
    petals:[paint(0xf5ebdd,0xe9d2c7,.82,3),paint(0xefbdc0,0xe3c4ba,.77,3)],
    throat:paint(0xdf9a85,0xbe7868,.71,3),
    pollen:paint(0xd8995d,0xc58552,.56,3),
    seed:paint(0x976343,0x5e3427,.28,4)
  }
  const foot=vec(0,-.012,0),form=variant%3,heading=rng()*TAU
  const lean=(rng()-.5)*.085,sideLean=(rng()-.5)*.05
  const d=direction(heading)
  const middle=step(foot,d,lean*.47+sideLean,.4794),top=step(foot,d,lean,1.02)
  const at=t=>t<.47?foot.clone().lerp(middle,t/.47):middle.clone().lerp(top,(t-.47)/.53)
  b.stalk([foot,middle,top],[.0072,.0048,.0022],stem,0,3,-.08,foot)
  for(let i=0;i<2;i++){
    const p=at(.56+i*.23),az=heading+(i?Math.PI:0)+.82+(rng()-.5)*.25
    buckLeaf(b,p,az,.161+.012*rng(),.033+.022*rng(),.124+.012*rng(),leafMat,0,.07+i*.13,h)
  }
  buckHead(b,top,0,.42,top,1,materials,rng,h)
  const farBranch=at(.80),farDirection=direction(heading+1.12)
  const farTip=step(farBranch,farDirection,.112,.105)
  b.thread(farBranch,farTip,.0029,heading+2.55,stem,0,.27,.54)
  buckHead(b,farTip,0,.48,farTip,.88,materials,rng,h)

  for(let i=0;i<2;i++){
    const p=at(.67+.14*i),az=heading+(i===0?-1:1)*(.82+.22*rng()),axis=direction(az)
    const tip=step(p,axis,.14+.025*rng(),.12+.05*rng())
    b.thread(p,tip,.0054,az+1.57,stem,1,.22+i*.04,.59,p,p)
    for(let s=0;s<2;s++){
      const a=az+(s?Math.PI:-Math.PI*.42)+(rng()-.5)*.2
      const base=s?p:p.clone().lerp(tip,.36)
      buckLeaf(b,base,a,.133+.023*rng(),.009+.037*rng(),.093+.017*rng(),leafMat,1,.41+i*.04,h,p)
    }
    buckHead(b,tip,1,.42+i*.04,p,.91,materials,rng,h)
  }

  for(let i=0;i<4;i++){
    const p=at(.46+i*.107),az=heading+i*1.91+(form-1)*.17+(rng()-.5)*.24
    const axis=direction(az),tip=step(p,axis,.12+.04*rng(),.11+.045*rng())
    const emerge=.18+i*.025
    b.stalk([p,tip],[.0029,.00105],stem,2,3,emerge,p,p)
    const mid=p.clone().lerp(tip,.56)
    for(const s of [-1,1]){
      const a=az+s*(.86+.18*rng())
      const base=s>0?mid:p.clone().lerp(tip,.21)
      buckLeaf(b,base,a,.115+.025*rng(),-.015+.059*rng(),.092+.012*rng(),leafMat,2,emerge+.19,h,p)
    }
    buckHead(b,tip,2,.46+i*.025,p,.86,materials,rng,h)
  }
  for(let i=0;i<2;i++){
    const p=at(.20+i*.22),az=heading+i*Math.PI+.72
    buckLeaf(b,p,az,.18,.04,.14,leafMat,2,.075+i*.09,h)
  }
}

export function bloomCropShape(kind,b,rng,helpers,variant=0){
  if(kind==='flax')flax(b,rng,helpers,variant)
  else if(kind==='buckwheat')buckwheat(b,rng,helpers,variant)
  else throw new RangeError(`Unknown flowering crop: ${kind}`)
}
