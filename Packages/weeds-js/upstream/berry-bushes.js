import {berry as emitBerry,blade as emitBlade,fanLeaf} from './botany.js'

const pi=Math.PI,tau=pi*2,golden=2.39996323

const configs={
  gooseberry:{height:1.05,canes:8,reach:.68},
  blueberry:{height:1.15,canes:7,reach:.61},
  raspberry:{height:1.50,canes:9,reach:.78}
}

function mix(a,b,t){return a+(b-a)*t}
function sample(path,t){
  const u=Math.max(0,Math.min(.999999,t))*(path.length-1),i=Math.floor(u)
  return path[i].clone().lerp(path[i+1],u-i)
}
function pointOnPath(path,t){
  if(t>=1)return path[path.length-1].clone()
  return sample(path,t)
}
function radiiFor(path,r0,r1){
  return path.map((_,i)=>mix(r0,r1,i/(path.length-1)))
}
function compactPath(path,radii,role='lateral'){
  const last=path.length-1
  const ids=role==='main'?[0,4,5,last]:[0,Math.round(last*.5),last]
  return {path:ids.map(i=>path[i]),radii:ids.map(i=>radii[i])}
}
function mainCanePath(root,angle,height,reach,bend,hang,h,kind,count=7,interior=false){
  const d=h.direction(angle),side=h.across(d),path=[]
  for(let i=0;i<count;i++){
    const t=i/(count-1)
    const outer=clamp01((t-.70)/.30),arch=outer*outer*(3-2*outer)
    const u=interior?.07*t+.93*Math.pow(t,1.12):
      t<.70?.44*Math.pow(clamp01(t/.70),1.08):.44+.56*arch
    const shoulder=height*.86*clamp01(t/.70)
    const y=interior?height*(.08*t+.91*Math.pow(t,1.08))+.008*Math.sin(pi*t):
      t<.70?shoulder:height*(.86+.15*outer-.22*outer*outer)-hang*outer*outer
    const sway=(.018+bend)*Math.sin(angle*1.7+t*4.2)*t*t
    const p=h.step(root,d,reach*u,y,sway)
    p.addScaledVector(side,.022*Math.sin(t*pi*1.65+angle)*t)
    path.push(p)
  }
  // Give the lower cane a little sweep before it turns into its loaded arch.
  // Keep the shoulder and fruit-bearing outer span fixed so cluster positions
  // remain stable in the view and across compact/detail geometry.
  if(!interior)for(let j=1;j<4;j++){
    const u=j/4,curve=Math.sin(pi*u),p=path[j].lerpVectors(path[0],path[4],u)
    p.addScaledVector(side,(.018+.016*Math.sin(angle*1.9))*curve)
    p.y+=height*.046*curve
    path[j]=p
  }
  if(!interior){
    // Let the last cane section sag under its own tips while preserving the
    // established outer fruit node at t=.91.
    const droop=.044+.16*hang
    path[5].y+=droop*.46/.54
    path[6].y-=droop
  }
  return path
}

function clamp01(x){return Math.max(0,Math.min(1,x))}

function lateralPath(origin,angle,length,rise,hang,h,count=4){
  const d=h.direction(angle),side=h.across(d),path=[]
  for(let i=0;i<count;i++){
    const t=i/(count-1),u=.18*t+.82*t*t
    const curve=Math.sin(pi*t)
    const p=h.step(origin,d,length*u,rise*(.20*t+.80*u)+(.027+.024*length)*curve,
      .013*Math.sin(angle+2.4*t)*t)
    p.addScaledVector(side,(.009+.052*length)*curve)
    if(hang)p.y-=hang*t*t
    path.push(p)
  }
  return path
}

function makeLeafPlan(kind,origin,angle,size,level,paletteIndex,rng,h){
  const d=h.direction(angle),side=h.across(d),base=h.step(origin,d,.014,.006)
  if(kind==='raspberry'){
    const length=size*(.81+.22*rng()),spread=size*(.41+.12*rng())
    const rachisEnd=h.step(base,d,length*.55,.012*size)
    const leaves=[]
    const count=rng()>.48?5:3
    if(count===5){
      for(const sign of [-1,1]){
        const q=origin.clone().lerp(rachisEnd,.394)
        leaves.push({base:q,angle:angle+sign*.94,length:length*.56,width:spread*.70,rise:.004,arch:.006})
      }
    }
    for(const sign of [-1,1]){
      const q=origin.clone().lerp(rachisEnd,.686)
      leaves.push({base:q,angle:angle+sign*.66,length:length*.73,width:spread*.79,rise:.006,arch:.008})
    }
    leaves.push({base:rachisEnd,angle:angle+.06*(rng()-.5),length:length*.91,width:spread,rise:.008,arch:.01})
    return {kind:'compound',origin,base,angle,length,level,paletteIndex,leaves,side,
      rachisEnd,attachment:origin}
  }
  if(kind==='gooseberry'){
    return {kind:'fan',origin,base,angle,length:size*.76,radius:size*.56,
      level,paletteIndex,side,attachment:origin}
  }
  return {kind:'blade',origin,base,angle,length:size*.94,width:size*.46,
    rise:size*(rng()-.22)*.42,arch:size*(.18+.38*rng()),level,paletteIndex,side,attachment:origin}
}

function makeCluster(kind,anchor,angle,index,rng,h,scale=1){
  const d=h.direction(angle),side=h.across(d)
  const birth=.205+((index*.61803398875)%1)*.28
  if(kind==='gooseberry'){
    const down=h.vec(d.x*.28,-1,d.z*.28).normalize()
    const center=anchor.clone().addScaledVector(down,.039*scale)
    const count=2+(index%3===0?1:0)
    const fruit=[]
    for(let i=0;i<count;i++){
      const radial=h.direction(angle+pi*.43+tau*i/count)
      const p=center.clone().addScaledVector(radial,.0256*scale)
      p.y-=scale*(.007+.014*(i%2))
      fruit.push({center:p,radius:(.0165+.0024*rng())*scale,elongation:1.11+.12*rng()})
    }
    return {kind,anchor,angle,birth,center,down,fruit,scale,index,flower: index%4===1}
  }
  if(kind==='blueberry'){
    const axis=h.vec(d.x*.45,-.66,d.z*.45).normalize()
    const center=anchor.clone().addScaledVector(axis,.039*scale)
    const count=4+(index%3)
    const fruit=[]
    for(let i=0;i<count;i++){
      const a=i*tau/count+angle*.37,ring=(.031+.004*rng())*scale
      const p=center.clone().addScaledVector(side,Math.cos(a)*ring)
        .addScaledVector(d,Math.sin(a)*ring)
      p.y+=scale*((i%2)*.017-.016)
      fruit.push({center:p,radius:(.0117+.002*rng())*scale,elongation:.94+.12*rng()})
    }
    return {kind,anchor,angle,birth,center,axis,fruit,scale,index,flower:index%5===2}
  }
  const axis=h.vec(d.x*.27,-1,d.z*.27).normalize()
  const center=anchor.clone().addScaledVector(axis,.045*scale)
  return {kind,anchor,angle,birth,center,axis,scale,index,flower:index%4===2}
}

// All randomness is consumed while the botanical scaffold is authored.
// Compact emission therefore shares the same roots, branches and harvest IDs.
function makePlan(name,rng,h,variant){
  const c=configs[name],variantId=Math.abs(variant|0)%3
  const heightScale=[.975,1.035,.945][variantId]
  const spreadScale=[.96,1.07,1.015][variantId]
  const caneCount=c.canes+(variantId===2?1:0)
  const trunk=h.paint(name==='raspberry'?0x668443:name==='blueberry'?0x71523a:0x66503a,
    0x725336,.27)
  const twig=h.paint(name==='blueberry'?0x8e6945:name==='raspberry'?0x758647:0x7a6648,
    0x82613d,.29)
  const greens=(name==='gooseberry'?[0x3f712e,0x568b37,0x66943b,0x477637]:
    name==='blueberry'?[0x3c6b3b,0x548449,0x6a9553,0x507942]:
      [0x3b7038,0x518544,0x668d3f,0x477643])
    .map((fresh,i)=>h.paint(fresh,name==='raspberry'?[0x927c3a,0xa38942,0x987743,0x9a8241][i]:
      name==='blueberry'?[0x9a8241,0x9d8644,0x9a7e3d,0x9d8748][i]:
        [0x9c7d39,0xa38a45,0x9a7736,0xa28642][i],.76,h.leaf))
  const flowers=name==='gooseberry'?
    [h.paint(0xe7d8bd,0xf2d6c6,.82,h.flower),h.paint(0xd99e9d,0xebc2b5,.78,h.flower)]:
    name==='blueberry'?
      [h.paint(0xf1eddd,0xf7dfc5,.89,h.flower),h.paint(0xe4dcc8,0xf5dfcc,.86,h.flower)]:
        [h.paint(0xf0e9d4,0xf7d6cf,.84,h.flower),h.paint(0xe6e1ca,0xf2d2c7,.84,h.flower)]
  const podFresh=name==='gooseberry'?0xa9bf58:name==='blueberry'?0x8eb55c:0x9fbd58
  const podRipe=name==='gooseberry'?[0xc2cb56,0xe0c875,0xc5583d][variantId]:
    name==='blueberry'?[0x394977,0x394b84,0x3a4b70][variantId]:
      [0xc92748,0xd83856,0xb91f3d][variantId]
  const podMat=h.paint(podFresh,podRipe,name==='gooseberry'?.53:name==='blueberry'?.19:.33,h.pod)
  const skinMarks=name==='gooseberry'?
    h.paint(0xd1d86e,0xf0df98,.88,h.pod):
      h.paint(name==='blueberry'?0xa9ba9d:0xc2b347,
        name==='blueberry'?0xcbd0d9:0xefcc55,.72,h.pod)
  const dry=h.paint(name==='blueberry'?0x93a45e:0x84613b,
    name==='blueberry'?0xd5d5c7:0x76513a,.43,h.pod)
  const branches=[],leaves=[],clusters=[],blossoms=[]
  let clusterIndex=0

  for(let i=0;i<caneCount;i++){
    const phase=i*golden+(rng()-.5)*.26
    const d=h.direction(phase),root=h.step(h.vec(),d,.018+.022*rng(),-.006)
    const height=c.height*heightScale*(.833+.251*rng())
    const reach=c.reach*spreadScale*(.73+.42*Math.sqrt((i+.7)/caneCount))*(.92+.18*rng())
    const bend=(rng()-.5)*.042
    const hang=name==='raspberry'?.065+.055*rng():.035+.035*rng()
    const path=mainCanePath(root,phase,height*1.032,reach*.875,bend,hang,h,name,7)
    const baseRadius=name==='raspberry'?.0092:name==='blueberry'?.011:.0125
    branches.push({path,radii:radiiFor(path,baseRadius,.0018),material:trunk,
      level:0,attachment:root,role:'main'})

    const mainLeafTs=name==='raspberry'?[.20,.33,.46,.59,.72,.84,.94]:
      [.17,.26,.35,.44,.53,.62,.71,.81,.92]
    for(let j=0;j<mainLeafTs.length;j++){
      const t=mainLeafTs[j],at=pointOnPath(path,t),sideSign=j%2?1:-1
      const angle=phase+sideSign*(.55+.48*rng())+(rng()-.5)*.24
      const size=(name==='gooseberry'?.118:name==='blueberry'?.137:.151)*
        (1-.18*t)*(.90+.24*rng())*[.98,1.03,1.08][variantId]
      const tier=name==='blueberry'?j%3:j%4===2?1:j%5===4?2:0
      const leafPlan=makeLeafPlan(name,at,angle,size,tier,(i+j)%greens.length,rng,h)
      leafPlan.compactKeep=j===2||j===4||j===6
      leaves.push(leafPlan)
    }
    const terminalLeaf=makeLeafPlan(name,path[path.length-1],phase+1.02+(rng()-.5)*.24,
      (name==='gooseberry'?.136:name==='blueberry'?.151:.163),0,
      (i+2)%greens.length,rng,h)
    terminalLeaf.compactKeep=i%2===0
    leaves.push(terminalLeaf)

    const lateralTs=name==='raspberry'?[.34,.54,.72,.84]:[.27,.42,.57,.72,.84]
    for(let j=0;j<lateralTs.length;j++){
      const t=lateralTs[j],origin=pointOnPath(path,t)
      const sign=(j+i)%2?1:-1
      const sideAngle=phase+sign*(.72+.25*rng())+(rng()-.5)*.30
      const length=(name==='raspberry'?.32:name==='blueberry'?.25:.26)*
        (1-.17*t)*(.87+.25*rng())*spreadScale
      const rise=(name==='raspberry'?.052:name==='blueberry'?.062:.073)+.078*rng()-.122*(j===lateralTs.length-1)
      const branchLevel=j===0||j===lateralTs.length-1?0:j%2?1:2
      const lateral=lateralPath(origin,sideAngle,length,rise,name==='raspberry'?.035+.035*rng():0,h,5)
      const r0=baseRadius*(.62+.14*rng())
      branches.push({path:lateral,radii:radiiFor(lateral,r0,.00115),material:twig,
        level:branchLevel,attachment:origin,role:'lateral'})

      const leafTs=name==='raspberry'?[.16,.56,.96]:[.15,.36,.58,.80,.96]
      for(let k=0;k<leafTs.length;k++){
        const at=pointOnPath(lateral,k===leafTs.length-1?1:leafTs[k])
        const leafAngle=sideAngle+(k%2?-1:1)*(.56+.36*rng())
        const size=(name==='gooseberry'?.104:name==='blueberry'?.122:.137)*(.91+.19*rng())
        const leafLevel=Math.max(branchLevel,name==='blueberry'&&j===0&&k!==0&&k!==4?
          (k%2?1:2):k===3&&j%2?2:0)
        const leafPlan=makeLeafPlan(name,at,leafAngle,size,leafLevel,(i+j+k)%greens.length,rng,h)
        const terminalLeafIndex=name==='raspberry'?2:4
        if(leafLevel===branchLevel&&branchLevel>0)leafPlan.attachment=origin
        leafPlan.compactKeep=(j===0||j===lateralTs.length-1)&&k===terminalLeafIndex
        leaves.push(leafPlan)
        if(name!=='raspberry'&&k%2===0&&(j===0||j===lateralTs.length-1)){
          const companion=at
          const second=makeLeafPlan(name,companion,leafAngle+(k%4===0?1:-1)*.92,
            size*.82,Math.max(1,leafLevel),(i+j+k+2)%greens.length,rng,h)
          second.compactKeep=false
          leaves.push(second)
        }
      }

      // One bent third-order fork breaks the repeated V and fills the outside
      // of the crown with leafy tips. It appears at close range only.
      if(j===1){
        const forkOrigin=pointOnPath(lateral,.57),forkSign=i%2?1:-1
        const forkAngle=sideAngle+forkSign*(.94+.23*rng())
        const fork=lateralPath(forkOrigin,forkAngle,.105+.055*rng(),.025+.055*rng(),
          name==='raspberry'?.018:0,h,4)
        const forkTier=2
        branches.push({path:fork,radii:radiiFor(fork,r0*.66,.0008),material:twig,
          level:forkTier,attachment:forkOrigin,role:'twig'})
        const at=pointOnPath(fork,.96),a=forkAngle-.54
        const leafPlan=makeLeafPlan(name,at,a,.108+.028*rng(),forkTier,
          (i+j+2)%greens.length,rng,h)
        leafPlan.compactKeep=false
        leaves.push(leafPlan)
      }
      if(name==='raspberry'&&j===lateralTs.length-1){
        const tip=lateral[lateral.length-1],cluster=makeCluster(name,tip,sideAngle,clusterIndex++,rng,h,
          .91+.18*rng())
        clusters.push(cluster)
      }
      if(name!=='raspberry'&&j===lateralTs.length-1){
        const tip=lateral[lateral.length-1]
        const cluster=makeCluster(name,tip,sideAngle,clusterIndex++,rng,h,.91+.19*rng())
        clusters.push(cluster)
      }
    }

    if(i%2===0){
      const anchor=pointOnPath(path,.91)
      const cluster=makeCluster(name,anchor,phase+.22,clusterIndex++,rng,h,.86+.18*rng())
      // Sparse secondary clusters break up the outer fruit line.
      clusters.push(cluster)
    }
  }

  // Upright interior renewal shoots carry foliage through the open center.
  // The outer canes still define the low, arched skirt of the shrub.
  const innerCount=2+(variantId===2?1:0)
  for(let i=0;i<innerCount;i++){
    const angle=.43+i*golden+(rng()-.5)*.24,d=h.direction(angle)
    const root=h.step(h.vec(),d,.009+.019*rng(),-.006)
    const height=c.height*heightScale*(.93+.18*rng())
    const reach=.115+.055*rng(),path=mainCanePath(root,angle,height,reach,
      (rng()-.5)*.025,.018+.022*rng(),h,name,7,true)
    const radius=name==='raspberry'?.007:name==='blueberry'?.008:.009
    branches.push({path,radii:radiiFor(path,radius,.0012),material:twig,level:0,
      attachment:root,role:'inner'})
    for(let j=0;j<5;j++){
      const t=[.26,.42,.58,.74,.90][j],at=pointOnPath(path,t)
      const leafAngle=angle+(j%2?1:-1)*(.64+.27*rng())
      const size=(name==='gooseberry'?.133:name==='blueberry'?.149:.161)*(.91+.19*rng())
      const leafPlan=makeLeafPlan(name,at,leafAngle,size,j===0?0:j%2?1:2,
        (i+j+1)%greens.length,rng,h)
      leafPlan.compactKeep=j===3
      leaves.push(leafPlan)
    }
  }

  // Keep the flowering season visible at a handful of fruiting nodes. These
  // are separate organs, so the host can fade flowers as fruit matures.
  for(const cluster of clusters){
    if(!cluster.flower)continue
    const n=cluster.kind==='blueberry'?h.vec(.22,-.91,.34).normalize():
      h.vec(.25,.91,.18).normalize()
    const position=cluster.center.clone().addScaledVector(n,
      cluster.kind==='raspberry'?.012:.018)
    blossoms.push({position,anchor:cluster.anchor,normal:n,
      angle:cluster.angle,kind:cluster.kind,radius:cluster.kind==='gooseberry'?.012:
        cluster.kind==='blueberry'?.014:.016,level:0,
      birth:.16+((cluster.index*7)%9)*.021,phase:cluster.index*golden})
  }
  return {name,branches,leaves,clusters,blossoms,greens,flowers,podMat,skinMarks,dry,trunk,twig,
    height:c.height*heightScale,reach:c.reach*spreadScale}
}

function emitBranch(b,branch,compact){
  if(compact&&branch.level!==0)return
  const reduced=compact&&branch.role==='lateral'?
    {path:[branch.path[0],branch.path.at(-1)],radii:[branch.radii[0],branch.radii.at(-1)]}:
    compact?compactPath(branch.path,branch.radii,branch.role):branch
  const {path,radii}=reduced
  const level=compact?0:branch.level
  const sides=compact?3:branch.role==='main'?5:radii[0]<.006?3:4
  if(compact&&branch.role==='lateral'){
    for(const angle of [0,Math.PI*.5])b.thread(path[0],path[1],radii[0]*1.17,angle,branch.material,0,-.2,.3,path[0],path[0])
    return
  }
  const start=b.mark()
  b.stalk(path,radii,branch.material,level,sides,-.2,branch.attachment,branch.attachment)
  b.attach(start,level,branch.attachment)
}

// Use a small fan in place of each group of adjacent leaflets. All
// three blades start at the cane, even when the petioles disappear.
function emitCompactKiteCluster(b,h,plan,mat){
  const root=plan.origin,roll=.483*Math.cos(plan.angle*2.365+root.y*6.37)
  const extent=plan.kind==='compound'?1.29:plan.kind==='blade'?1.317:1.929
  const size=plan.length*extent
  for(const sign of [-1,0,1]){
    const a=plan.angle+sign*1.056,d=h.direction(a),side=h.across(d)
    const length=size*(sign?.92:1.076),width=length*.426
    const lean=roll-.32+sign*.421*Math.sin(5.41*a+root.y)
    const tip=h.step(root,d,length,length*lean)
    const mid=h.step(root,d,length*.49,length*(.59*lean+.169))
    const n=h.vec(-lean*d.x,1,-lean*d.z).normalize()
    const offset=.56*Math.sin(plan.angle*1.37+3.46*root.x+sign)
    side.applyAxisAngle(tip.clone().sub(root).normalize(),offset)
    const first=b.point(root,n,mat,0,0,.68,root,0,-.2)
    b.point(tip,n,mat,1,0,1.075,root,0,-.2)
    for(const z of [-1,1]){
      const p=mid.clone().addScaledVector(side,z*width)
      const edge=b.point(p,n.clone().addScaledVector(side,.613*z).normalize(),mat,.52,z,.931,root,0,-.2)
      b.triangle(first,edge,first+1,0)
    }
  }
}

function emitFanLeaf(b,h,leafPlan,mat,compact){
  const level=leafPlan.level
  const start=b.mark(),d=h.direction(leafPlan.angle)
  const tilt=.836*Math.sin(leafPlan.angle*4.385+leafPlan.base.y*2.11)
  const normal=h.vec(-d.x*tilt,.75,-d.z*tilt).normalize()
  if(!compact){
    b.thread(leafPlan.origin,leafPlan.base,.00146,leafPlan.angle+pi*.5,mat,level,-.2,.34,
      leafPlan.origin,leafPlan.origin)
  }
  fanLeaf(b,h,leafPlan.base.clone().addScaledVector(normal,-leafPlan.radius*.14),normal,leafPlan.radius,mat,level,leafPlan.angle,
    {lobes:5,fold:compact?.39:.43,point:.035,teeth:compact?.055:.075,
      count:compact?6:level===0?10:level===1?15:20})
  if(!compact&&level===2){
    // Five raised palmate veins meet at the petiole instead of crossing the
    // lobes as flat painted lines.
    for(let i=0;i<5;i++){
      const a=leafPlan.angle+(i-2)*.46
      const tip=h.step(leafPlan.base,h.direction(a),leafPlan.radius*.70,.011)
      b.thread(leafPlan.base,tip,.00065,a+pi*.5,mat,2,-.2,.20,
        leafPlan.origin,leafPlan.origin)
    }
  }
  b.attach(start,level,leafPlan.attachment)
}

function emitSimpleBlade(b,h,plan,mat,compact){
  const level=plan.level,start=b.mark()
  if(!compact){
    b.thread(plan.origin,plan.base,.00135,plan.angle+pi*.5,mat,
      level,-.2,.27,plan.origin,plan.origin)
  }
  emitBlade(b,h,plan.base,plan.angle,plan.length,plan.rise,plan.width,mat,level,
    plan.arch,plan.angle*.73,compact?.055:.17,
    level===0?5:level===1?6:7)
  if(!compact&&level===2){
    const tip=h.step(plan.base,h.direction(plan.angle),plan.length*.76,plan.rise*.78)
    b.thread(plan.base,tip,.00072,plan.angle+pi*.5,mat,2,-.2,.24,plan.origin,plan.origin)
  }
  b.attach(start,level,plan.attachment)
}

// Individual leaflets start on the rachis. The centre crease, pointed
// tip and uneven margin use the same few triangles as a flat fan.
function emitCompoundLeaf(b,h,plan,mat){
  const level=plan.level,start=b.mark(),steps=3+level
  b.thread(plan.origin,plan.rachisEnd,.00254,plan.angle+pi*.5,mat,
    level,-.2,.64,plan.origin,plan.origin)
  for(const {base,angle,length,width,rise,arch} of plan.leaves){
    const d=h.direction(angle),s=h.across(d)
    const lean=.386*Math.sin(angle*2.621+plan.origin.y*7.3)
    const grade=rise+length*lean
    const n=h.vec(-d.x*lean,1,-d.z*lean).normalize()
    const roll=.45*Math.cos(angle*3.1+base.y*2.34)
    s.applyAxisAngle(d,roll);n.applyAxisAngle(d,roll)
    const spine=h.step(base,d,length*.429,.429*grade+arch)
    const id=b.point(spine,n,mat,.429,0,1.083,base,level,-.2)
    for(let i=0;i<2*steps;i++){
      const side=i<steps?-1:1,t=i<steps?i/steps:2-i/steps
      const end=i===0||i===steps
      const lift=end?0:Math.sin(pi*t)
      const reach=width*(.544-.166*t)*lift**.643
      const tooth=i%2?.119:-.071
      const p=h.step(base,d,length*t,grade*t+arch*lift)
        .addScaledVector(s,side*reach*(1+tooth))
        .addScaledVector(n,-reach*(.311+tooth))
      const face=n.clone().addScaledVector(d,(t-.5)*.51).addScaledVector(s,end?0:.543*side).normalize()
      b.point(p,face,mat,t,end?0:side,.755+.23*t+.066*side,base,level,-.2)
    }
    b.fan(id,2*steps,level)
  }
  b.attach(start,level,plan.attachment)
}

function emitGooseberryStripes(b,h,berry,cluster,markMat,compact){
  if(compact)return
  const {center,radius:r,elongation}=berry,segments=5
  for(let k=0;k<3;k++){
    const azimuth=cluster.angle+k*tau/3+.21
    const start=b.mark()
    let previous
    for(let j=0;j<=segments;j++){
      const latitude=mix(-.83,.88,j/segments)
      const width=.028*Math.sin((j+.4)/(segments+1)*pi)
      const ring=Math.cos(latitude),y=Math.sin(latitude)*r*elongation
      const row=[]
      for(const sign of [-1,1]){
        const a=azimuth+sign*width
        const normal=h.vec(Math.cos(a)*ring/r,Math.sin(latitude)/(r*elongation),
          Math.sin(a)*ring/r).normalize()
        const p=h.vec(center.x+Math.cos(a)*ring*r,center.y+y,center.z+Math.sin(a)*ring*r)
          .addScaledVector(normal,r*.013)
        row.push(b.point(p,normal,markMat,j/segments,sign,.98,cluster.anchor,2,
          cluster.birth,cluster.anchor))
      }
      if(previous){
        b.triangle(previous[0],row[0],previous[1],2)
        b.triangle(row[0],row[1],previous[1],2)
      }
      previous=row
    }
    b.attach(start,2,cluster.anchor)
  }
}

function emitFruitTip(b,h,berry,cluster,material,compact){
  if(compact)return
  const p=berry.center.clone().add(h.vec(0,berry.radius*berry.elongation*1.045,0))
  const n=h.vec(0,1,0),radius=berry.radius*.19
  const start=b.mark(),center=b.point(p,n,material,.96,0,.76,cluster.anchor,1,
    cluster.birth,cluster.anchor)
  const count=5
  for(let i=0;i<count;i++){
    const a=cluster.angle+tau*i/count
    const q=p.clone().add(h.direction(a).multiplyScalar(radius))
    q.y-=radius*.35
    b.point(q,n,material,.94,0,.89,cluster.anchor,1,cluster.birth,cluster.anchor)
  }
  b.fan(center,count,1)
  b.attach(start,1,cluster.anchor)
}

function emitBlueberryScar(b,h,berry,cluster,material,compact){
  if(compact)return
  const p=berry.center.clone().add(h.vec(0,berry.radius*berry.elongation*.96,0))
  const n=h.vec(0,1,0),r=berry.radius*.23,start=b.mark()
  const center=b.point(p,n,material,1,0,.78,cluster.anchor,1,cluster.birth,cluster.anchor)
  for(let i=0;i<5;i++){
    const a=cluster.angle+i*tau/5
    const outer=p.clone().add(h.vec(Math.cos(a)*r,0,Math.sin(a)*r))
    const inner=p.clone().add(h.vec(Math.cos(a+.48)*r*.38,-r*.13,Math.sin(a+.48)*r*.38))
    b.point(outer,n,material,.88,0,.74,cluster.anchor,1,cluster.birth,cluster.anchor)
    b.point(inner,n,material,.93,0,.84,cluster.anchor,1,cluster.birth,cluster.anchor)
    const a0=center+1+i*2
    b.triangle(center,a0,a0+1,1)
  }
  b.attach(start,1,cluster.anchor)
}

function emitFlower(b,h,blossom,colors,compact){
  const level=compact?0:blossom.level,center=blossom.position
  if(compact){
    const attach=blossom.anchor
    for(let i=0;i<3;i++){
      const d=h.direction(blossom.angle+tau*i/3),side=h.across(d),r=blossom.radius
      const end=center.clone().addScaledVector(d,r)
      const n=blossom.normal,start=b.point(attach,n,colors[0],0,0,.7,attach,0,blossom.birth)
      for(const z of [-1,1])b.point(end.clone().addScaledVector(side,r*.61*z),n,colors[i%2],1,z,1.08,attach,0,blossom.birth)
      b.triangle(start,start+1,start+2,0)
    }
    return
  }
  const {paint,flower}=h
  const calyx=paint(blossom.kind==='gooseberry'?0x869b4d:
    blossom.kind==='blueberry'?0x78914c:0x668346,
    0x90844c,.57,flower)
  const start=b.mark(),birth=blossom.birth
  const axis=blossom.normal.clone().normalize(),phase=blossom.phase
  const base=center.clone().addScaledVector(axis,-blossom.radius*.13)
  b.stalk([blossom.anchor,base],[.0016,.0011],calyx,level,3,birth,
    blossom.anchor,blossom.anchor)
  const petals=5
  for(let i=0;i<petals;i++){
    const a=phase+i*tau/petals,d=h.direction(a)
    const radial=d.addScaledVector(axis,blossom.kind==='blueberry'?.31:.12).normalize()
    b.petal(center,radial,axis,blossom.radius*(i%2?.92:1.03),
      colors[i%colors.length],level,birth,blossom.anchor,compact)
  }
  const core=center.clone().addScaledVector(axis,blossom.radius*.12)
  const coreId=b.point(core,axis,colors[0],.7,0,1.1,blossom.anchor,level,birth,
    blossom.anchor)
  const coreCount=4
  for(let i=0;i<coreCount;i++){
    const q=core.clone().add(h.direction(phase+i*tau/coreCount).multiplyScalar(blossom.radius*.16))
    b.point(q,axis,colors[1%colors.length],.62,0,.94,blossom.anchor,level,birth,
      blossom.anchor)
  }
  b.fan(coreId,coreCount,level)
  b.attach(start,level,blossom.anchor)
}

function emitGooseberryCluster(b,h,cluster,plan,compact){
  const stemMat=h.paint(0x879a45,0xa58a4d,.45,h.pod)
  const anchor=cluster.anchor,center=cluster.center,birth=cluster.birth
  if(compact)b.thread(anchor,center,.00125,cluster.angle+pi*.5,stemMat,0,birth,.3,anchor,anchor)
  else b.stalk([anchor,center],[.0026,.0013],stemMat,0,4,birth,anchor,anchor)
  if(compact){
    emitBerry(b,h,center,.021,1.20,plan.podMat,0,birth,anchor,3)
    return
  }
  for(const berry of cluster.fruit){
    const p=berry.center
    const joint=anchor
    const stemEnd=p.clone().addScaledVector(cluster.down,-berry.radius*.68)
    b.stalk([center,stemEnd],[.00165,.00085],stemMat,0,3,birth,joint,joint)
    emitBerry(b,h,p,berry.radius,berry.elongation,plan.podMat,0,birth,joint,8,true)
    emitGooseberryStripes(b,h,berry,cluster,plan.skinMarks,compact)
    emitFruitTip(b,h,berry,cluster,plan.dry,compact)
  }
}

function emitBlueberryCluster(b,h,cluster,plan,compact){
  const stemMat=h.paint(0x869a50,0x99744a,.43,h.pod),anchor=cluster.anchor
  const base=cluster.center.clone().addScaledVector(cluster.axis,-.009)
  const birth=cluster.birth
  if(compact)b.thread(anchor,base,.00125,cluster.angle+pi*.5,stemMat,0,birth,.3,anchor,anchor)
  else b.stalk([anchor,base],[.0025,.0012],
    stemMat,0,4,birth,anchor,anchor)
  if(compact){
    emitBerry(b,h,cluster.center,.021,.93,plan.podMat,0,birth,anchor,3)
    return
  }
  for(let i=0;i<cluster.fruit.length;i++){
    const berry=cluster.fruit[i],p=berry.center
    b.stalk([base,p],[.00155,.00082],stemMat,0,3,birth,anchor,anchor)
    emitBerry(b,h,p,berry.radius,berry.elongation,plan.podMat,0,birth,anchor,7,true)
    emitBlueberryScar(b,h,berry,cluster,plan.skinMarks,compact)
  }
}

// A drupelet grows out of the solid berry. Its base sits inside the
// receptacle, so the triangle budget can go to the exposed curved face.
function drupelet(b,h,center,radial,axis,r,mat,level,birth,joint,phase,turn){
  const n=radial.clone().addScaledVector(axis,phase*.345).normalize()
  const u=h.vec().crossVectors(n,axis).normalize(),v=h.vec().crossVectors(n,u)
  const sides=phase>0&&phase<.66?6:5
  const rim=b.mark()
  for(let j=0;j<2;j++){
    const offset=j?.534:-.378
    const radius=j?.913:.932
    for(let i=0;i<sides;i++){
      const a=i*tau/sides+turn+(j?.557:0)
      const ray=u.clone().multiplyScalar(Math.cos(a)).addScaledVector(v,Math.sin(a))
      const face=ray.clone().multiplyScalar(radius).addScaledVector(n,offset).normalize()
      const p=center.clone().addScaledVector(ray,r*radius).addScaledVector(n,r*offset)
      b.point(p,face,mat,j?.693:.31,Math.sin(a),j?.933:.438,joint,level,birth,center)
    }
  }
  const cap=b.point(center.clone().addScaledVector(n,r),n,mat,.945,0,1.103,joint,level,birth,center)
  for(let i=0;i<sides;i++){
    const a=rim+i,c=rim+(i+1)%sides
    b.triangle(a,c,a+sides,level)
    b.triangle(c,c+sides,a+sides,level)
    b.triangle(a+sides,c+sides,cap,level)
  }
}

function emitRaspberryCluster(b,h,cluster,plan,compact){
  const stemMat=h.paint(0x758946,0x718342,.39,h.pod),anchor=cluster.anchor
  const axis=cluster.axis,center=cluster.center,birth=cluster.birth
  const start=center.clone().addScaledVector(axis,-.019*cluster.scale)
  if(compact)b.thread(anchor,center,.00145,cluster.angle+pi*.5,stemMat,0,birth,.28,anchor,anchor)
  else b.stalk([anchor,start,center.clone().addScaledVector(axis,-.004)],
    [.00235,.00183,.00142],stemMat,0,4,birth,anchor,anchor)
  emitBerry(b,h,center,compact?.021:.0153*cluster.scale,1.24,plan.podMat,0,birth,
    anchor,compact?3:6)
  if(compact)return
  const radialA=h.direction(cluster.angle+.62)
  radialA.addScaledVector(axis,-radialA.dot(axis)).normalize()
  const radialB=h.vec().crossVectors(axis,radialA).normalize()
  const rows=[{t:.184,count:6,r:.0107,tier:1},{t:.43,count:7,r:.0131,tier:2},
    {t:.661,count:6,r:.0118,tier:1},{t:.876,count:4,r:.0065,tier:2}]
  let index=0
  for(const row of rows){
    for(let i=0;i<row.count;i++){
      const angle=tau*(i+(row.t>.7?.24:row.t>.5?.026:row.t>.3?.49:.19))/row.count+cluster.angle*.14
      const radial=radialA.clone().multiplyScalar(Math.cos(angle))
        .addScaledVector(radialB,Math.sin(angle))
      const p=start.clone().addScaledVector(axis,(row.t+.023*Math.sin(index*7.9+cluster.angle))*.037*cluster.scale)
        .addScaledVector(radial,row.r*cluster.scale)
      const radius=.00618*cluster.scale*(.994+.089*Math.sin(index*2.13+cluster.angle))
      const tint=index%5===0?h.paint(0xb7c967,0xd83451,.391,h.pod):plan.podMat
      drupelet(b,h,p,radial,axis,radius,tint,row.tier,birth,anchor,2*row.t-1,angle*.867)
      index++
    }
  }
  // A small recessed crown makes the drupelet aggregate read as a hollow
  // raspberry when the stem is lifted. It shares the fruit's harvest joint.
  const cavity=start.clone().addScaledVector(axis,.002)
  const inner=b.point(cavity,axis,plan.skinMarks,.2,0,.65,anchor,1,birth,anchor)
  for(let i=0;i<5;i++){
    const a=cluster.angle+i*tau/5
    const q=cavity.clone().addScaledVector(radialA,Math.cos(a)*.0035)
      .addScaledVector(radialB,Math.sin(a)*.0035)
    b.point(q,axis,plan.skinMarks,.3,0,.75,anchor,1,birth,anchor)
  }
  b.fan(inner,5,1)

  // The small green collar belongs to the picked berry, so it shares the
  // same organ, birth clock and attachment as every drupelet.
  const calyx=h.paint(0x657d33,0x63833c,.48,h.pod),calyxStart=b.mark()
  for(let i=0;i<5;i++){
    const a=cluster.angle+pi/5+i*tau/5
    const radial=radialA.clone().multiplyScalar(Math.cos(a))
      .addScaledVector(radialB,Math.sin(a))
    const side=h.vec().crossVectors(axis,radial).normalize()
    const base=start.clone().addScaledVector(radial,.0018*cluster.scale)
    const outer=base.clone().addScaledVector(radial,.0134*cluster.scale)
      .addScaledVector(axis,-.0048*cluster.scale)
    const middle=base.clone().addScaledVector(radial,.0065*cluster.scale).addScaledVector(axis,-.0012*cluster.scale)
    const left=middle.clone().addScaledVector(side,-.0033*cluster.scale)
    const right=middle.clone().addScaledVector(side,.0033*cluster.scale)
    const normal=radial.clone().addScaledVector(axis,.42).normalize()
    const k=b.point(base,normal,calyx,.94,0,.92,anchor,1,birth,anchor)
    b.point(left,normal,calyx,.86,-1,.88,anchor,1,birth,anchor)
    b.point(outer,normal,calyx,.74,0,1.02,anchor,1,birth,anchor)
    b.point(right,normal,calyx,.86,1,.88,anchor,1,birth,anchor)
    b.triangle(k,k+1,k+2,1)
    b.triangle(k,k+2,k+3,1)
  }
  b.attach(calyxStart,1,anchor)
}

function emitCluster(b,h,cluster,plan,compact){
  if(cluster.kind==='gooseberry')emitGooseberryCluster(b,h,cluster,plan,compact)
  else if(cluster.kind==='blueberry')emitBlueberryCluster(b,h,cluster,plan,compact)
  else emitRaspberryCluster(b,h,cluster,plan,compact)
}

function emitThorns(b,h,plan,compact){
  if(compact)return
  const thorn=h.paint(0x7f6a43,0x755938,.24)
  if(plan.name!=='raspberry')return
  for(let i=0;i<plan.branches.length;i++){
    const branch=plan.branches[i]
    if(branch.role!=='main'||i%2)continue
    for(const t of [.29,.56,.78]){
      const base=pointOnPath(branch.path,t)
      const a=(i*golden)+t*5.2,dir=h.direction(a)
      const tip=h.step(base,dir,.012,.007)
      b.stalk([base,tip],[.0011,.00004],thorn,2,3,-.2,base,base)
    }
  }
}

/**
 * Emit one naturally structured edible shrub into the shared plant builder.
 * All dimensions are local metres; every fruit bunch has a stable, unique
 * picking clock shared by its berries, pedicels, scars and harvest details.
 */
export function berryBushShape(name,b,rng,h,variant=0,compact=false){
  if(!Object.hasOwn(configs,name))throw new RangeError(`Unknown berry bush: ${name}`)
  const plan=makePlan(name,rng,h,variant)
  for(const branch of plan.branches)emitBranch(b,branch,compact)
  for(const leafPlan of plan.leaves){
    if(compact&&!leafPlan.compactKeep)continue
    const mat=plan.greens[leafPlan.paletteIndex]
    if(compact)emitCompactKiteCluster(b,h,leafPlan,mat)
    else if(leafPlan.kind==='fan')emitFanLeaf(b,h,leafPlan,mat,false)
    else if(leafPlan.kind==='compound')emitCompoundLeaf(b,h,leafPlan,mat)
    else emitSimpleBlade(b,h,leafPlan,mat,false)
  }
  for(const cluster of plan.clusters)emitCluster(b,h,cluster,plan,compact)
  for(const blossom of plan.blossoms)emitFlower(b,h,blossom,plan.flowers,compact)
  emitThorns(b,h,plan,compact)
}
