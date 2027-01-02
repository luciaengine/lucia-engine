import {Vector3} from 'three'
import {stream,clamp01,ease} from './branching.js'
import {crownLight} from './crown-light.js'

// Follow the low, outward continuation of each scaffold. Its tallest
// daughter is often an upright leader, carrying a different load.
function spreadLimbs(nodes,{nodes:rest,woodForm:f,leader,seed},count){
  const h=f.height,random=stream(seed+9271)
  const limbs=[],arm=[],path=[]
  for(let i=leader+1;i<nodes.length;i++){
    const {parent,dir,p}=nodes[i],start=nodes[parent].p
    if(parent<=leader&&start.y<.282*h&&dir.y<.74&&count[i]>5){
      const axis=dir.clone().setY(0).normalize()
      arm[i]={start,axis,load:random.range(.22,.37),lift:random.range(.68,1.01),
        sweep:random.range(-.39,.39),reach:0,
        weight:1-.79*ease((start.y/h-.19)/.084)}
      limbs.push(arm[i])
    }else arm[i]=arm[parent]
    const bough=arm[i]
    if(!bough||!count[i])continue
    const reach=p.dot(bough.axis)-bough.start.dot(bough.axis)-.51*Math.max(0,p.y-bough.start.y-h*.094)
    if(reach>bough.reach){bough.reach=reach;bough.end=i}
  }
  for(const limb of limbs){
    if(limb.reach<.19*h)continue
    limb.stretch=1.09-.186*ease((limb.reach/h-.38)/.16)
    limb.kink=random.range(0,6.28)
    let size=0
    for(let i=limb.end;arm[i]===limb;i=nodes[i].parent)path[i]=size++
    for(let i=limb.end;arm[i]===limb;i=nodes[i].parent)path[i]=1-path[i]/size
  }
  const motion=[],along=new Vector3()
  for(let i=leader+1;i<nodes.length;i++){
    const limb=arm[i]
    if(!limb)continue
    const {p,dir,parent}=nodes[i],base=nodes[parent].p
    const span=rest[i].p.distanceTo(rest[parent].p)
    const t=path[i],before=p.clone()
    if(t){
      // A loaded limb rolls over its shoulder, bows down, then turns
      // back towards the light. Keep the crooks in the original wood.
      const rise=.29*(1-ease(t/.31))-limb.load*Math.sin(Math.PI*ease((t-.12)/.64))+
        limb.lift*ease((t-.56)/.44)+.163*Math.sin(16*t+limb.kink)
      const {x,z}=limb.axis,swing=limb.sweep*Math.sin(9*t)
      along.set(.79*dir.x+.32*x-swing*z,.26*dir.y+rise,.79*dir.z+.32*z+swing*x)
      const spanLimit=ease((Math.hypot(base.x,base.z)/h-.43)*9)
      along.normalize().multiplyScalar(span*(limb.stretch-.18*spanLimit))
      if(motion[parent])p.add(motion[parent])
      p.sub(base).lerp(along,limb.weight).add(base)
      const brace=1+.22*limb.weight*(1-ease((t-.6)/.33))
      nodes[i].radius=Math.min(nodes[parent].radius*.982,nodes[i].radius*brace)
    }else if(motion[parent]){
      // Let a rising fork recover some height instead of bending the
      // entire crown down by the same amount as its attachment point.
      p.addScaledVector(motion[parent],1-.116*Math.max(0,dir.y))
    }
    const floor=Math.max(f.lift,h*.126)
    if(p.y<floor+.035*h)p.y=floor+.035*h*Math.exp((p.y-floor)/(.035*h)-1)
    p.sub(base).clampLength(.79*span,1.13*span).add(base)
    dir.subVectors(p,base).normalize()
    motion[i]=before.subVectors(p,before)
  }
  roundBends(nodes,rest,leader)

  // A wide, loaded arm should still fit the tree's growing space.
  // Shorten the winter extensions of that arm together, retaining
  // independent lengths and the upturn at each of its outer buds.
  const extent=new Float32Array(nodes.length)
  for(let i=nodes.length-1;i>leader;i--){
    const {parent,p}=nodes[i]
    extent[i]=Math.max(extent[i],Math.hypot(p.x,p.z))
    extent[parent]=Math.max(extent[i],extent[parent])
  }
  const reach=1.062*f.spread*h
  for(let i=leader+1;i<nodes.length;i++){
    const {parent,p,dir,root,rootBranch}=nodes[i]
    if(root||rootBranch)continue
    const base=nodes[parent].p
    if(extent[i]<=reach&&!motion[parent]){motion[i]=null;continue}
    const before=p.clone()
    if(motion[parent])p.add(motion[parent])
    if(extent[i]>reach){
      const span=rest[i].p.distanceTo(rest[parent].p)
      const shorten=reach/extent[i]
      p.sub(base)
      p.x*=shorten;p.z*=shorten
      p.clampLength(.79*span,1.13*span).add(base)
      dir.subVectors(p,base).normalize()
    }
    motion[i]=before.subVectors(p,before)
  }
  return limbs.filter(b=>b.reach>=.19*h)
}

// Share a sharp crook between neighbouring internodes on the same
// axis. A side branch keeps its departure angle at the socket.
function roundBends(nodes,rest,leader){
  const main=new Uint32Array(nodes.length)
  for(let i=leader+1;i<nodes.length;i++){
    const {parent,radius,reach}=nodes[i]
    if(reach&&(!main[parent]||nodes[main[parent]].radius<radius))main[parent]=i
  }
  const tangent=new Vector3()
  for(let i=leader+1;i<nodes.length;i++){
    const {parent,p,dir,root,rootBranch}=nodes[i]
    if(root||rootBranch)continue
    const base=nodes[parent],next=nodes[main[i]]
    const span=rest[i].p.distanceTo(rest[parent].p)
    tangent.copy(dir)
    if(main[parent]===i&&parent>leader)tangent.addScaledVector(base.dir,.43*ease(1.38*(1-dir.dot(base.dir))))
    if(main[i])tangent.addScaledVector(next.dir,.39*ease(1.38*(1-dir.dot(next.dir))))
    p.sub(base.p).lerp(tangent.setLength(span),.82).clampLength(.79*span,1.13*span).add(base.p)
    dir.subVectors(p,base.p).normalize()
  }
}

// The two longest opposing limbs define the spread of the crown.
// Favour the outside of their forks. Keep weaker twigs bare around
// natural gaps in the wood, including the shoots behind the gap.
function budSupply(nodes,limbs,h,seed,count){
  const axis=new Vector3(),delta=new Vector3(),r=stream(seed+1655)
  let span=0
  for(const a of limbs)for(const b of limbs){
    delta.subVectors(nodes[a.end].p,nodes[b.end].p).setY(0)
    const length=delta.length()*(a.weight+b.weight)
    if(length>span){span=length;axis.copy(delta)}
  }
  const growth=new Float32Array(nodes.length).fill(1)
  if(!span)return growth
  const spread=axis.length()*.5
  axis.normalize()
  const u=nodes.map(n=>n.p.dot(axis)/spread)
  // After losing a leader the same leaf area sits in a much shorter
  // crown. Follow the surviving wood and allow wider pools of shade.
  let height=0,centreOfMass=0,weight=0
  for(let i=1;i<nodes.length;i++){
    if(!count[i])continue
    const y=nodes[i].p.y/h
    height=Math.max(height,y)
    const w=ease((y-.4)/.31)
    centreOfMass+=w*u[i]
    weight+=w
  }
  const compact=ease((.93-height)/.15)
  const offset=compact*centreOfMass/Math.max(1,weight)
  const gaps=[]
  for(const side of [-1,1,0]){
    let best=Infinity,centre
    const base=(side?r.range(.40,.49):r.range(.62,.73))*(1-.17*compact)
    for(let i=0;i<18;i++){
      const x=side?side*r.range(.31,.60)*(1-.21*compact)+.46*offset:offset+r.range(-.24,.24)
      const y=base+r.range(-.081,.081)
      let cost=0
      for(let j=0;j<nodes.length;j++){
        const dy=nodes[j].p.y/h-y,dx=(u[j]-x)*.45
        if(Math.abs(dy)>.11||Math.abs(dx)>.11)continue
        cost+=Math.max(0,1-96*(dx*dx+dy*dy))*(.07+nodes[j].radius/h*80)
      }
      if(cost<best){best=cost;centre={x,y}}
    }
    gaps.push({...centre,tilt:r.range(-.42,.42),width:side?r.range(.135,.198):r.range(.10,.145),
      loss:side?.74+.26*compact:.48+.52*compact})
  }
  const cohort=[]
  for(let i=1;i<nodes.length;i++){
    const {p,parent}=nodes[i]
    if(!count[i])continue
    if(count[i]<=10)cohort[i]=cohort[parent]??r.range(.46,1.52)
    let weight=cohort[i]??1
    for(const {x,y,tilt,width,loss} of gaps){
      const dx=(u[i]-x)/(width+.158*compact),dy=(p.y/h-y)/(.067+.065*compact)+tilt*dx
      weight*=1-loss*(1-ease((dx*dx+dy*dy-.32)/1.37))
    }
    const lower=ease((.4-p.y/h)*7)*ease((Math.hypot(p.x,p.z)/spread-.51)*3.2)
    let end=0
    for(const limb of limbs)end=Math.max(end,limb.weight*ease(1-p.distanceTo(nodes[limb.end].p)/(.126*h)))
    growth[i]=weight*(1+1.17*lower+2.6*end)
  }
  return growth
}

// Competing shoots share a light well. Measure congestion at the flush,
// not the socket: two shoots leaving the same fork in opposite directions
// can both win. Try side buds on the outer shoulders before stacking yet
// another shoot on a sunlit tip. Do not colonise the clear lower vault.
function fillMantle(nodes,count,growth,h,seed){
  const random=stream(seed+4889),sites=[],density=new Map()
  const axis=new Vector3(),p=new Vector3(),socket=new Vector3()
  for(let k=1;k<nodes.length;k++){
    const {p,reach}=nodes[k]
    if(!count[k]||!reach||p.y<.28*h||growth[k]<.46)continue
    const radius=Math.hypot(p.x,p.z)/h
    const shell=Math.hypot(radius,Math.max(0,p.y/h-.49)*.89)
    if(shell>.33&&shell<.57)sites.push(k)
  }
  // Trilinear footprint, about the width of a pair of terminal fans.
  function crowd(at,plant){
    const x=at.x*.74,y=at.y*.74,z=at.z*.74
    const a=Math.floor(x),b=Math.floor(y),c=Math.floor(z)
    let sum=0
    for(let i=0;i<8;i++){
      const key=a+(i&1)+256*(b+((i>>1)&1)+256*(c+(i>>2)))
      const w=(i&1?x-a:1-x+a)*(i&2?y-b:1-y+b)*(i&4?z-c:1-z+c)
      const n=density.get(key)??0
      if(plant)density.set(key,n+w)
      sum+=n*w
    }
    return sum
  }
  function cost(k,at,dir){
    const occupied=crowd(p.copy(at).addScaledVector(dir,.64),false)
    return (1+occupied)/(.15+.85*ease(growth[k]*1.95))
  }
  return (site,at,dir)=>{
    let score=cost(site,at,dir)
    if(sites.length&&at.y>.28*h)for(let j=0;j<4;j++){
      const k=sites[Math.floor(random()*sites.length)],node=nodes[k]
      socket.lerpVectors(node.p,nodes[node.parent].p,random()*.85)
      axis.setFromSphericalCoords(1,random.range(.32,2.26),random()*Math.PI*2)
        .addScaledVector(node.dir,.33).normalize()
      const next=1.65*cost(k,socket,axis)
      if(next<score){
        score=next;site=k
        at.copy(socket);dir.copy(axis)
      }
    }
    crowd(p.copy(at).addScaledVector(dir,.64),true)
    return site
  }
}

// The dormant skeleton and bud transforms are shared by all seasons.
// Evaluate the last flush on that frame, then bake the lit, loaded pose
// once for the three representations and the close-up replacements.
export function summerCrown(tree,frame){
  const {nodes:rest,tips,carriers,woodForm,seed,basal}=frame
  const light=crownLight(tree,woodForm),random=stream(seed+1847)
  const id=new Map(rest.map((node,i)=>[node,i]))
  const count=new Uint32Array(rest.length),rank=new Uint32Array(rest.length)
  for(const tip of tips)count[id.get(tip)]=1
  for(let i=rest.length-1;i>0;i--)count[rest[i].parent]+=count[i]

  // A bough and its competing laterals share the same lever. Integrate
  // the exposed growing tips to find its centre of production.
  const boughs=[],branch=[],exposure=new Float32Array(rest.length)
  const scale=tree.height/18
  for(let i=1;i<rest.length;i++){
    const {parent,p}=rest[i]
    rank[i]=rank[parent]+1
    if(!count[i])continue
    exposure[i]=light(p.x,p.y,p.z)
    if(rank[i]<12||count[i]>tips.length/8)continue
    let arm=branch[parent]
    if(!arm){
      arm={start:rest[parent].p,axis:new Vector3(),area:0,
        strength:random.range(.51,1.34),sag:random.range(-.46,2.1),compact:random.range(.19,.35)}
      boughs.push(arm)
    }
    branch[i]=arm
    if(!rest[i].kids.length){
      const area=.075+exposure[i]**2
      arm.axis.addScaledVector(p,area)
      arm.area+=area
    }
  }
  const bend=stream(seed+6281)
  for(const arm of boughs){
    const {axis,start}=arm
    if(!arm.area)continue
    const {x,y,z}=axis.multiplyScalar(1/arm.area)
    const [east,west,south,north,zenith]=light.sun.map(sample=>sample(x,y,z))
    const pull=new Vector3(east-west,zenith*.35,south-north)
    const length=axis.sub(start).length()
    arm.lever=axis.clone().multiplyScalar(1/Math.max(.01,length*length))
    arm.bend=axis.clone().multiplyScalar(.29*(arm.strength-.94))
      .addScaledVector(pull,.145*length)
    arm.twist=new Vector3(-axis.z,0,axis.x).normalize().multiplyScalar(length*random.range(-.109,.109))
    // Older upright leaders shift the load across a succession of
    // forks. Carry both changes of direction into their laterals.
    const steep=clamp01((axis.y/Math.max(.01,length)-.34)*1.6)
    const swing=steep*Math.min(1.09*scale,length*.16)
    const angle=bend.range(-Math.PI,Math.PI)
    const radial=start.clone().setY(0).normalize()
    arm.elbow=new Vector3(Math.cos(angle),0,Math.sin(angle))
    if(arm.elbow.dot(radial)<0)radial.negate()
    arm.elbow.lerp(radial,.64).setLength(swing)
    arm.node=bend.range(.23,.39)
    arm.bend.y-=Math.min(1,length/(4*scale))*arm.sag*scale
    arm.bend.y=Math.min(tree.height-start.y-axis.y,arm.bend.y)
  }

  const nodes=rest.map(n=>({...n,p:n.p.clone(),dir:n.dir.clone()}))
  const along=new Vector3()
  for(let i=1;i<nodes.length;i++){
    const {p,dir,parent}=nodes[i],arm=branch[i]
    if(arm?.lever){
      along.subVectors(p,arm.start)
      const t=along.dot(arm.lever)
      const weight=clamp01(t*1.19)
      along.addScaledVector(arm.axis,-t)
      p.addScaledVector(along,-arm.compact*weight).addScaledVector(arm.bend,weight*Math.min(1.12,t))
      p.addScaledVector(arm.axis,-.105*Math.max(0,t-1))
      p.addScaledVector(arm.twist,Math.sin(3.75*Math.min(1.23,t))*weight)
      const u=t-arm.node
      const elbow=clamp01(t/arm.node)-2.08*ease(u/.27)+1.73*ease((u-.27)/.23)-.65*ease((u-.50)/.25)
      p.addScaledVector(arm.elbow,elbow)
      // Bending changes a joint angle much more than internode length.
      const distance=rest[i].p.distanceTo(rest[parent].p)
      const delta=p.sub(nodes[parent].p)
      delta.clampLength(.79*distance,1.13*distance).add(nodes[parent].p)
      dir.subVectors(p,nodes[parent].p).normalize()
    }else if(!count[i]&&!nodes[i].root&&!nodes[i].rootBranch){
      p.add(nodes[parent].p).sub(rest[parent].p)
    }
  }

  const limbs=frame.leader?spreadLimbs(nodes,frame,count):[]
  const growth=budSupply(nodes,limbs,tree.height,seed,count)

  // Dark buds stay dormant. Reinvest their leaf area at the ends of
  // well-lit laterals. Retain the prototype's fixed shoot count.
  const cumulative=new Float64Array(tips.length)
  let supply=0
  for(let i=0;i<tips.length;i++){
    const k=id.get(tips[i]),arm=branch[k]
    const score=Math.max(.045,exposure[k]-.093)*(arm?.strength??.72)*
      (1-.36*clamp01((rest[k].p.y/tree.height-.68)*4))
    supply+=score**1.55*growth[k]
    cumulative[i]=supply
  }
  const loss=stream(seed+3194)
  function release(sample,site){
    const draw=sample(),node=nodes[site]
    // Occasional side buds break on the lit shoulders of older forks.
    // Keep the shaded lower scaffolds and the bases of leaders clear.
    if(node.reach>2.8*scale&&node.kids.length>1&&node.p.y>.45*tree.height&&
      node.radius<.0085*tree.height&&draw<.74*exposure[site])return site
    const target=draw*supply
    let lo=0,hi=tips.length-1
    while(lo<hi){
      const mid=(lo+hi)>>1
      if(target<cumulative[mid])hi=mid
      else lo=mid+1
    }
    return id.get(tips[lo])
  }
  const pos=new Vector3(),axis=new Vector3()
  const compete=fillMantle(nodes,count,growth,tree.height,seed)
  const living=new Uint8Array(nodes.length)
  let minX=0,minZ=0,maxX=0,maxZ=0
  const instances=tree.instances.map((row,j)=>{
    if(j>=tips.length&&j<tips.length+basal)return row
    let k=id.get(carriers[j])
    const vigour=branch[k]?.strength??.72
    const keep=clamp01(3.2*(exposure[k]-.16))*vigour
    // A lost fork must not reseed every surviving shoot after it.
    const shaded=random()>keep||rest[k].reach>2.8*scale
    const draw=shaded?random:loss
    const dark=shaded||loss()>growth[k]
    if(dark)k=release(draw,k)
    const {p,parent,dir}=nodes[k]
    const length=rest[k].p.distanceTo(rest[parent].p)
    const t=dark?draw()*.91:pos.fromArray(row,1).distanceTo(rest[k].p)/Math.max(.0001,length)
    pos.lerpVectors(p,nodes[parent].p,t)
    const [variant,,,,yaw,pitch,r,g,b]=row
    axis.setFromSphericalCoords(1,pitch,yaw)
    axis.addScaledVector(dir,dark?.53:.21)
    axis.x+=.37*(light.sun[0](p.x,p.y,p.z)-light.sun[1](p.x,p.y,p.z))
    axis.z+=.37*(light.sun[2](p.x,p.y,p.z)-light.sun[3](p.x,p.y,p.z))
    axis.normalize()
    k=compete(k,pos,axis)
    living[k]=1
    minX=Math.min(minX,pos.x);maxX=Math.max(maxX,pos.x)
    minZ=Math.min(minZ,pos.z);maxZ=Math.max(maxZ,pos.z)
    return [variant,pos.x,pos.y,pos.z,Math.atan2(axis.x,axis.z),Math.acos(axis.y),r,g,b]
  })
  for(let k=nodes.length-1;k>0;k--){
    const n=nodes[k]
    if(living[k])living[n.parent]=1
    else if(n.reach&&!n.spent)n.dormant=true
  }
  const span=(maxX-minX+maxZ-minZ)/(2*tree.height)
  return {...frame,woodForm:frame.bole,instances,nodes,span,tips:tips.map(tip=>nodes[id.get(tip)])}
}
