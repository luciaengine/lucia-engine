import {stream,tau} from '../random.js'
import {habits,foliage,openGrown} from './habits.js'
import {growFrame,thicken,settle,straighten} from './growth.js'
import {frameOf,shootVariants,mergeShoots,variantCount} from './shoots.js'
import {flexNodes,woodMesh,finishTwigs} from './wood.js'
import {lightVolume} from './volume.js'
import {shootRadius} from './buds.js'
import {fitSprays} from './sprays.js'
import {rigTree,limbWood} from './sprung.js'

export const packetCount=10240
// Thinnest wood in metres, and shares of the full number of sides and rings.
// loose is how far a coarse limb may cut its bends, in metres.
export const woodLevels=[
  {tips:true,least:.0036,fine:.0012,blades:900,litter:1300,soil:[18,96]},
  {least:.006,sides:.48,rings:.46,loose:.0045,litter:1500,soil:[12,56]},
  {least:.0135,sides:.32,rings:.34,loose:.015,litter:700,soil:[6,28]},
  {least:.040,sides:.16,rings:.11,loose:.08,joined:false,litter:260,soil:[3,14]}
]

// A tree reaches its full height late, and its shape changes on the way: a
// young one climbs, with a narrow crown of few boughs on a smooth stem.
export const heightAt=(age,height=18)=>height*(.40+.60*age)
function younger(habit,age){
  const y=1-age,shape=o=>o&&{...o,...o.lower&&{lower:Math.round(o.lower*age**2)},...o.clumps&&{clumps:Math.round(o.clumps*(1-.35*y))},...o.reach&&{reach:o.reach*(1-.28*y)},...o.middle&&{middle:o.middle*(1+.10*y)},...o.climb!==undefined&&{climb:o.climb+.6*y},...o.leader&&{leader:o.leader.map(v=>v+(.78-v)*y)}}
  return {...habit,plan:habit.plan&&{...shape({climb:0,...habit.plan}),cloud:habit.plan.cloud*(1+.30*y),droop:(habit.plan.droop??0)*age**2,gap:(habit.plan.gap??0)*age,kink:habit.plan.kink*(1-.5*y),lean:habit.plan.lean*age},
    forms:habit.forms?.map(shape),wild:null,snags:Math.round(habit.snags*age),burls:age**2}
}

/** Grow one tree. Returns plain arrays, so the call can move to a worker. */
export function growCanopy(kind='oak',{seed=1,height=18,age=1,neighbours=[],habit:own,limbs=null,later=null}={}){
  if(!Object.hasOwn(habits,kind))throw new RangeError('Unknown species '+kind)
  if(!(height>0&&Number.isFinite(height)&&Number.isFinite(seed)&&age>0&&age<=1))throw new RangeError('Check seed, height and age')
  // Keep the established juvenile and planted forms. The wider dome,
  // taper and shoulder pruning belong only to mature trees in the open.
  const base=habits[kind],form=own??(age===1?openGrown[kind]:undefined)
  const grown={...base,...form,plan:base.plan&&{...base.plan,...form?.plan}},habit=age<1?younger(grown,age):grown,leaf=foliage[kind]
  // A leader that loses the race early leaves a wreck. Draw again.
  let frame
  for(let turn=0;turn<5;turn++){
    frame=growFrame(habit,{seed:seed+turn*7919,height,years:Math.round(habit.years*(.45+.55*age)),neighbours})
    if(frame.nodes.length>habit.least*age)break
  }
  const {nodes}=frame
  thicken(nodes,habit.girth*height*(.35+.65*age),habit.tip,habit.heavy)
  settle(nodes,habit);straighten(nodes)
  taper(nodes,habit.taper)
  flexNodes(nodes,frame.height,seed)
  const shoots=shootVariants(leaf,1)
  const {packets,count,sockets}=dress(nodes,habit,seed,height,age,kind)
  // Twigs that carry nothing would hang in the air as bare wires.
  const kept=new Uint8Array(nodes.length)
  for(let i=nodes.length-1;i>=0;i--){
    const n=nodes[i]
    if(n.leafy||n.dead&&n.radius>.05)kept[i]=1
    if(kept[i]&&n.parent>=0)kept[n.parent]=1
  }
  for(const n of nodes)n.kids=n.kids.filter(k=>kept[k])
  // Wood is as thick as the leaves it carries ask for. A limb that lost its
  // twigs would otherwise end in a sawn stump.
  const carried=new Float32Array(nodes.length)
  for(let i=nodes.length-1;i>=0;i--){
    const n=nodes[i]
    if(!kept[i])continue
    if(n.leafy)carried[i]++
    if(n.parent>=0)carried[n.parent]+=carried[i]
  }
  const need=i=>nodes[i].radius/Math.sqrt(carried[i]),middle=[]
  nodes.forEach((n,i)=>{if(kept[i]&&!n.dead&&carried[i]>30)middle.push(need(i))})
  const fair=Math.max(need(0),1.8*(middle.sort((a,b)=>a-b)[middle.length>>1]??0))
  nodes.forEach((n,i)=>{if(kept[i]&&!n.dead)n.radius=Math.max(habit.tip,Math.min(n.radius,fair*Math.sqrt(carried[i])))})
  // Nor is any wood thicker than its reach allows, or a branch would end in a
  // blunt fist. Length grows with thickness to the power 2/3 (McMahon and
  // Kronauer, Journal of Theoretical Biology 59, 1976).
  const reach=new Float32Array(nodes.length)
  for(let i=nodes.length-1;i>0;i--){
    const n=nodes[i],p=nodes[n.parent]
    if(!kept[i])continue
    if(!n.dead)n.radius=Math.min(n.radius,habit.tip+.0115*reach[i]**1.5)
    reach[n.parent]=Math.max(reach[n.parent],reach[i]+Math.hypot(n.x-p.x,n.y-p.y,n.z-p.z))
  }
  // The low bough stands out in the open and keeps the girth it was given.
  for(const n of nodes)if(n.girth)n.radius=n.girth
  // A twig ends where its last shoot begins, or a bare wire sticks out.
  for(const n of nodes)if(n.cut&&!n.kids.length&&n.parent>=0){
    const p=nodes[n.parent],t=Math.min(1,n.cut+.03)
    n.x=p.x+(n.x-p.x)*t;n.y=p.y+(n.y-p.y)*t;n.z=p.z+(n.z-p.z)*t
  }
  const tree={kind,seed,height:frame.height,size:height,diameter:2*nodes[0].radius,nodes,packets,count,shoots,volume:lightVolume(packets,count,shoots.area,height,leaf)}
  // Before the finest twigs move, all levels share one set of limbs.
  if(limbs)tree.limbs=rigTree(nodes,packets,count,shoots,limbs)
  // A worker hands the rig over before the finer wood is done. Keep what that
  // wood needs to find its limbs.
  const rig=tree.limbs&&{segments:tree.limbs.segments.slice()}
  // The two finer levels of the wood take longer than all the rest. They can
  // come later, the coarser one first. Until then their places stay empty.
  const wood=level=>{
    const shape={nodes,seed,flute:habit.flute,burls:habit.burls}
    if(level!==woodLevels[3])return limbWood(rig,woodMesh(shape,level))
    // Keep an unusually tall or vigorous tree within the same 100 m
    // envelope as the standard 18 m tree. Leave room for 1,280 cards.
    let factor=Math.max(1,height/18),mesh
    do{
      mesh=woodMesh(shape,{...level,least:level.least*factor,sides:level.sides/factor})
      factor*=1.25
    }while(mesh.index.length>3*3400&&factor<64)
    return limbWood(rig,mesh)
  }
  tree.wood=[null,null,wood(woodLevels[2]),wood(woodLevels[3])]
  // Refine in order, even if a loader asks for level zero first. No close
  // geometry needs to be built or transferred for the opening view.
  let middleWood,fineWood
  const medium=()=>middleWood??=wood(woodLevels[1])
  const fine=()=>{
    if(!fineWood){
      medium()
      finishTwigs(nodes,kind,seed,height,habit.tip)
      fineWood=wood(woodLevels[0])
      sockets(fineWood)
    }
    return fineWood
  }
  if(later){later(medium);later(fine)}
  else{tree.wood[1]=medium();tree.wood[0]=fine()}
  return tree
}

// A stem gets thinner on its way up, also where it carries no branches yet.
function taper(nodes,share=0){
  if(!share)return
  const fork=Math.min(...nodes.filter(n=>n.order===1&&n.radius>.03).map(n=>nodes[n.parent].y))
  for(const n of nodes)n.radius*=1-share*Math.min(1,n.y/fork)*Math.min(1,n.radius/.05)
}

// Shoots from the foot of the stem, as limes send up all their life: a few
// thin rods in a loose tuft or two, with leaves nearly down to the ground.
function sprout(nodes,count,seed){
  const r=stream(seed+61),R=nodes[0].radius,turn=r()*tau,list=[]
  for(let i=0;i<count;i++){
    const a=turn+(i%3?r.range(-.7,.7):r.range(2.2,3.6)),high=r.range(.3,1.05)*(1-.4*r()),parts=Math.max(2,Math.round(high/.28)),phase=r()*tau
    let parent=0,x=Math.cos(a)*R*1.12,z=Math.sin(a)*R*1.12,y=.02
    for(let k=0;k<=parts;k++){
      const last=nodes[parent],id=nodes.length,d=Math.hypot(x-last.x,y-last.y,z-last.z)||1
      nodes.push({x,y,z,dx:(x-last.x)/d,dy:(y-last.y)/d,dz:(z-last.z)/d,parent,order:1,age:2,light:.5,dead:false,thick:0,frame:false,kids:[],radius:.004+.006*(1-k/parts),flex:.02*(k/parts)**1.5,phase,sprout:true})
      nodes[parent].kids.push(id);if(k&&(k===parts||r()<.6))list.push(id)
      parent=id
      const out=(.10+.14*k/parts)*high/parts*2
      x+=Math.cos(a)*out+r.range(-.03,.03);z+=Math.sin(a)*out+r.range(-.03,.03);y+=high/parts
    }
  }
  return list
}

// One low bough below the crown: it leaves the stem a little upwards, sinks
// gently under its own load and carries side twigs along most of its length.
// Lengths in tree heights, turn is its heading in radians.
function lowBough(nodes,{at=.17,reach=.31,turn=0,rise=.24,sink=.05,twigs=15}={},seed,height){
  const r=stream(seed+67),H=height,run=reach*H,step=.012*H,list=[]
  let foot=0
  nodes.forEach((n,i)=>{if(!n.order&&Math.abs(n.y-at*H)<Math.abs(nodes[foot].y-at*H))foot=i})
  const phase=r()*tau,put=(parent,p,order,radius)=>{
    const last=nodes[parent],d=[p[0]-last.x,p[1]-last.y,p[2]-last.z],l=Math.hypot(...d)||1,id=nodes.length
    nodes.push({x:p[0],y:p[1],z:p[2],dx:d[0]/l,dy:d[1]/l,dz:d[2]/l,parent,order,age:2,light:.5,dead:false,thick:0,frame:false,kids:[],radius,girth:radius,flex:last.flex+l/H*Math.min(3.2,.05/Math.max(.004,radius)),phase})
    last.kids.push(id)
    return id
  }
  // A branch of its own length. Wood tapers towards the tip.
  const grow=(from,a,long,thick,order,climb,fall,bend,y0=nodes[from].y)=>{
    const n=Math.max(3,Math.round(long/step)),ids=[],o=nodes[from],wave=r()*tau,p=[o.x,o.y,o.z]
    let id=from
    for(let i=1;i<=n;i++){
      const t=i/n,b=a+bend*t+.10*Math.sin(5*t+wave)
      p[0]+=Math.cos(b)*long/n;p[2]+=Math.sin(b)*long/n
      const y=y0+long*(climb*t-(climb+fall)*t*t+.010*Math.sin(9*t+wave))
      id=put(id,[p[0],y,p[2]],order,thick*(1-t)**.8+.0036);ids.push(id)
    }
    return ids
  }
  const main=grow(foot,turn,run,.0038*H,1,rise,sink,r.range(-.12,.12),at*H)
  // The tip carries leaves of its own, or it would end as a bare stick.
  list.push(...main.slice(-5))
  for(let k=0;k<twigs;k++){
    const t=.24+.70*(k+.3*r())/twigs,from=main[Math.min(main.length-2,Math.round(t*main.length))],side=k%2?1:-1
    const long=run*(.13+.30*(1-t))*r.range(.8,1.15),twig=grow(from,turn+side*r.range(.75,1.05),long,.0010*H*(1.2-t),2,r.range(.02,.16),r.range(.10,.24),-side*.35)
    list.push(twig.at(-1),twig[twig.length*.45|0])
    for(let j=2,turned=1;j<twig.length-1;j+=2,turned=-turned){
      const u=j/twig.length,small=grow(twig[j],turn+side*.8+turned*r.range(.6,.95),long*(.16+.26*(1-u)),.0026,3,.1,.16,0)
      list.push(small.at(-1),small[small.length>>1])
    }
  }
  nodes[foot].phase=nodes[foot].phase||phase
  return list
}

// Hang a shoot on every living tip and on the young wood behind it.
//   0  position, scale   1  rotation   2  variant, phase, flex, tint
// Nodes in the 27 cells around a place. Sprays far from all others are what
// is left of a limb that lost its light. An old tree has dropped them.
function crowding(nodes,cell){
  const grid=new Map(),key=(x,y,z)=>(x+500)*1e6+(y+500)*1e3+z+500,at=v=>Math.floor(v/cell)
  for(const n of nodes){const k=key(at(n.x),at(n.y),at(n.z));grid.set(k,(grid.get(k)??0)+1)}
  // Neighbours in one cell share their answer.
  const sums=new Map()
  return n=>{
    const x=at(n.x),y=at(n.y),z=at(n.z),own=key(x,y,z)
    let sum=sums.get(own)
    if(sum===undefined){
      sum=0
      for(let a=-1;a<2;a++)for(let b=-1;b<2;b++)for(let c=-1;c<2;c++)sum+=grid.get(key(x+a,y+b,z+c))??0
      sums.set(own,sum)
    }
    return sum
  }
}

function cloudSizes(nodes,indices,cell){
  const groups=new Map(),name=n=>[n.x,n.y,n.z].map(v=>Math.floor(v/cell)).join()
  for(const i of indices){const k=name(nodes[i]);groups.set(k,{count:(groups.get(k)?.count??0)+1,id:0})}
  const sizes=[0]
  for(const [key,g] of groups){
    if(g.id)continue
    const stack=[key];let sum=0
    g.id=sizes.length
    while(stack.length){
      const k=stack.pop(),[x,y,z]=k.split(',').map(Number)
      sum+=groups.get(k).count
      for(let a=-1;a<2;a++)for(let b=-1;b<2;b++)for(let c=-1;c<2;c++){
        const m=`${x+a},${y+b},${z+c}`,o=groups.get(m)
        if(o&&!o.id){o.id=g.id;stack.push(m)}
      }
    }
    sizes.push(sum)
  }
  return i=>sizes[groups.get(name(nodes[i])).id]
}

function dress(nodes,habit,seed,height,age,kind){
  const radii=Array.from({length:variantCount},(_,v)=>shootRadius(kind,v))
  // A small tree has fewer shoots, not smaller leaves.
  const most=Math.round(packetCount*(.35+.65*age)*(habit.full??1)),full=1+.45*(1-age),few=(habit.full??1)**2 // A narrow crown has thin limbs with few tips each.
  const r=stream(seed+5),tips=[],sides=[],grow=stream(seed+17)
  nodes.forEach((n,i)=>{
    if(n.dead||n.parent<0||n.radius>.02||n.kids.length&&n.age>habit.leafYears+1||n.light<habit.dim)return
    ;(n.kids.length?sides:tips).push(i)
  })
  const crowd=crowding([...tips,...sides].map(i=>nodes[i]),height*.045),around=nodes.map(()=>0)
  for(const i of [...tips,...sides])around[i]=crowd(nodes[i])
  // Whatever hangs well below the limb it grew from broke off long ago.
  const floor=nodes.map(()=>-Infinity),hanging=habit.plan?.lower>0
  const skirt=n=>hanging&&n.y<height*.37&&Math.hypot(n.x,n.z)>height*.15
  nodes.forEach((n,i)=>{floor[i]=n.frame?n.y-height*(skirt(n)?.115:.022):n.parent<0?-Infinity:floor[n.parent]})
  // A long branch with a few last leaves is a bare hook against the sky.
  const load=new Float32Array(nodes.length),length=new Float32Array(nodes.length),bare=new Uint8Array(nodes.length)
  for(const i of tips)load[i]=1
  for(let i=nodes.length-1;i>0;i--){
    const n=nodes[i],p=nodes[n.parent]
    load[n.parent]+=load[i];length[n.parent]+=length[i]+Math.hypot(n.x-p.x,n.y-p.y,n.z-p.z)*18/height
  }
  const usual=tips.map(i=>around[i]).sort((a,b)=>a-b)[tips.length>>1]
  // In the open such a branch shows more than inside the leaves. The same
  // goes for thin wood that runs on through clear air, or hangs down.
  const close=crowding([...tips,...sides].map(i=>nodes[i]),height*.024),tight=tips.map(i=>close(nodes[i])).sort((a,b)=>a-b)[tips.length>>1]
  const open=new Float32Array(nodes.length),start=new Float32Array(nodes.length),high=new Float32Array(nodes.length),first=new Int32Array(nodes.length),low=new Float32Array(nodes.length),from=new Int32Array(nodes.length)
  const along=i=>{const n=nodes[i],p=nodes[n.parent]??n,d=[n.x-p.x,n.y-p.y,n.z-p.z],l=Math.hypot(...d)||1;return d.map(v=>v/l)}
  nodes.forEach((n,i)=>{
    const p=nodes[n.parent]
    if(!p){start[i]=high[i]=n.y;return}
    // Few twigs on wood that sags from its limb and climbs again: a loop of wire.
    from[i]=n.frame||p.frame?i:from[n.parent];low[i]=n.frame||p.frame?n.y:Math.min(low[n.parent],n.y)
    const base=nodes[nodes[from[i]].parent],loop=!n.frame&&Math.min(base.y,n.y)-low[i]>(load[from[i]]<40?.0055:load[from[i]]<200?.010:.02)*height
    const thin=n.radius<.055,around=crowd(n)/usual,clear=close(n)<habit.clearance*tight
    // The arch of a load-bearing bough may descend for metres. Look for
    // wire loops on its twigs relative to their own attachment instead.
    const arch=hanging&&n.frame&&n.order===1
    start[i]=thin&&!arch?start[n.parent]:n.y;high[i]=n.radius<.13&&!arch?Math.max(high[n.parent],n.y):n.y
    first[i]=thin&&nodes[n.parent].radius<.055?first[n.parent]:i
    const a=along(i),b=along(first[i]),ahead=a[0]*b[0]+a[1]*b[1]+a[2]*b[2],back=thin&&(close(n)<.45*tight&&ahead<-.1||
      close(n)<.85*tight&&ahead<.2&&a[1]>.35&&n.y<start[i])
    open[i]=thin&&clear?open[n.parent]+Math.hypot(n.x-p.x,n.y-p.y,n.z-p.z)*18/height:0
    if(arch)return
    if(skirt(n)&&(!n.frame||n.dy>-.65)){
      bare[i]=bare[n.parent]||open[i]>1||n.y<high[i]-.10*height||back&&loop?1:0
      return
    }
    bare[i]=bare[n.parent]||n.radius<.03&&load[i]<12&&length[i]>(habit.sparse*load[i]+.5)*Math.min(1,.3+.7*around)||
      open[i]>.8||thin&&n.y<start[i]-.018*height||n.y<high[i]-.035*height||back||loop?1:0
  })
  const near=pool=>pool.filter(i=>around[i]>=usual*habit.lonely&&nodes[i].y>floor[i]&&!bare[i])
  tips.splice(0,tips.length,...near(tips));sides.splice(0,sides.length,...near(sides))
  // A tuft without contact to the crown would float below it. Leaf groups are
  // joined over neighbouring cells, and the small ones go.
  const sizes=cloudSizes(nodes,[...tips,...sides],height*.02)
  const least=.036*few*(tips.length+sides.length),held=pool=>pool.filter(i=>sizes(i)>least*(habit.plan?.droop&&skirt(nodes[i])?.12:1))
  tips.splice(0,tips.length,...held(tips));sides.splice(0,sides.length,...held(sides))
  // A small tuft can touch the crown at its base yet sit alone on the
  // skyline. Inspect connected tips above the rounded shoulder separately.
  if(habit.roundTop){
    const high=i=>{
      const {x,y,z}=nodes[i]
      return y+.65*(x*x+z*z)/height>habit.roundTop*height
    }
    const above=[...tips,...sides].filter(high),heads=cloudSizes(nodes,above,height*.022)
    const minimum=.033*(tips.length+sides.length)*age**2
    const keep=pool=>pool.filter(i=>!high(i)||heads(i)>=minimum)
    tips.splice(0,tips.length,...keep(tips));sides.splice(0,sides.length,...keep(sides))
  }
  // A limb that kept only a handful of tips, far from the wood it leaves, is a
  // hook in the open.
  const left=new Float32Array(nodes.length),run=new Float32Array(nodes.length)
  for(const i of tips)left[i]=1
  for(let i=nodes.length-1;i>0;i--)left[nodes[i].parent]+=left[i]
  nodes.forEach((n,i)=>{
    const p=nodes[n.parent]
    if(p)run[i]=left[i]<48*few&&close(n)<habit.clearance*tight?run[n.parent]+Math.hypot(n.x-p.x,n.y-p.y,n.z-p.z)*18/height:run[n.parent]>.9?1:0
  })
  const whole=pool=>pool.filter(i=>run[i]<=.9)
  tips.splice(0,tips.length,...whole(tips));sides.splice(0,sides.length,...whole(sides))
  // What is left of a long thin limb after all this must still be worth it.
  left.fill(0);run.fill(0)
  for(const i of tips)left[i]=1
  for(let i=nodes.length-1;i>0;i--)if(left[i]){
    const n=nodes[i],p=nodes[n.parent]
    left[n.parent]+=left[i];run[n.parent]=Math.max(run[n.parent],run[i]+Math.hypot(n.x-p.x,n.y-p.y,n.z-p.z)*18/height)
  }
  bare.fill(0)
  nodes.forEach((n,i)=>{bare[i]=n.parent>=0&&(bare[n.parent]||n.frame&&left[i]<80*few&&run[i]>.9+.06*left[i]/few)?1:0})
  const worth=pool=>pool.filter(i=>!bare[i])
  tips.splice(0,tips.length,...worth(tips));sides.splice(0,sides.length,...worth(sides))
  // Some tips run ahead of the others, so that the outline ends in twigs.
  for(const i of tips)if(grow()<.20){
    const n=nodes[i],reach=height/18*(.15+.45*grow()**2)
    n.x+=n.dx*reach;n.y+=(n.dy+.15)*reach;n.z+=n.dz*reach;n.ahead=true
  }
  const list=tips.map(i=>[i,0])
  // Spread the rest of the budget over the side buds, twice if need be.
  for(let turn=0;turn<4&&list.length<most;turn++){
    const pool=turn%2?tips:sides,stride=Math.max(1,pool.length/(most-list.length))
    for(let k=0;k<pool.length&&list.length<most;k+=stride)list.push([pool[Math.floor(k)],1+turn])
  }
  const foot=[...habit.sprouts?sprout(nodes,habit.sprouts,seed):[],...habit.bough?lowBough(nodes,habit.bough,seed,height):[]],room=most-foot.length
  const stride=Math.max(1,list.length/room),chosen=foot.map(i=>[i,0]),packets=new Float32Array(packetCount*12)
  for(let k=0;k<list.length&&chosen.length<most;k+=stride)chosen.push(list[Math.floor(k)])
  const binding=new Uint32Array(chosen.length),alongBranch=new Float64Array(chosen.length)
  let count=0
  for(const [i,turn] of chosen){
    const n=nodes[i],p=nodes[n.parent],t=turn?r.range(.1,.95):n.ahead?.92:r.range(.35,.6)
    const d=[n.dx,n.dy+.12-(habit.hang??0),n.dz]
    if(turn){
      const a=r()*tau,w=r.range(.7,1.25)
      d[0]+=w*Math.cos(a);d[1]+=w*r.range(-.35,.75);d[2]+=w*Math.sin(a)
    }
    d[1]*=habit.level
    // A shoot that stands upright would show its whole spray as a tower.
    const out=Math.hypot(d[0],d[2]),lay=1.25*Math.abs(d[1])
    if(out<lay){const a=out>.05?Math.atan2(d[2],d[0]):r()*tau;d[0]=lay*Math.cos(a);d[2]=lay*Math.sin(a)}
    const q=frameOf(d,[r.range(-.35,.35),1,r.range(-.35,.35)])
    if(n.leafy)n.many=true
    n.leafy=true
    const scale=height/18*full*r.range(.84,1.14)*Math.min(1.08,Math.sqrt(stride))*(habit.large??1)*(n.sprout?r.range(.2,.34):turn?.88:n.ahead?.72:1)
    // New growth comes in groups, a limb at a time. Negative tint marks
    // the deeply shaded shoots at the foot of an old lime.
    const group=Math.sin(n.x*1.9+seed)*Math.sin(n.y*2.3+1)*Math.sin(n.z*2.1+2)
    const variant=Math.floor(r()*variantCount)
    // Keep this on the growth node. A worker can already have transferred
    // the packed shoots by the time the fine branches are ready.
    if(!n.cut||t>n.cut)n.neck=scale*radii[variant]
    packets.set([p.x+(n.x-p.x)*t,p.y+(n.y-p.y)*t,p.z+(n.z-p.z)*t,scale,...q,
      variant,n.phase,p.flex+(n.flex-p.flex)*t,n.sprout?-1:Math.min(1,Math.max(0,.5+.42*group+r.range(-.22,.22)))],12*count)
    alongBranch[count]=t
    n.cut=Math.max(n.cut??0,t);count++
  }
  // A fork can carry a spray partway along the moving internode. Keep
  // its coordinate, even after the coarse packets have left the worker.
  const sockets=wood=>fitSprays(nodes,kind,wood,packets,binding,chosen,alongBranch,height)
  return {packets:mergeShoots(packets,count,binding),count,sockets}
}
