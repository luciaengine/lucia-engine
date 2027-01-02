import {tau} from '../random.js'

// Make a station for each major limb, rather than snapping several to the
// nearest elbow and moving their bases after the limb has already been laid.
function forkStations(trunk,plan,H,top,count,r){
  if(!plan.forkSpan||count<2)return
  const first=plan.bole*H,last=Math.min(top*.96,first+plan.forkSpan*H),gap=(last-first)/(count-1)
  if(gap<=0)return
  const old=trunk.slice(),end=old.at(-1)
  old.push([end[0],top,end[2]])
  const points=old.filter(p=>p[1]<first-.6*gap),indices=[]
  for(let i=0;i<count;i++){
    const y=first+gap*(i+(i&&i<count-1?r.range(-.24,.24):0))
    const j=old.findIndex(p=>p[1]>=y),a=old[j-1],b=old[j],t=(y-a[1])/(b[1]-a[1])
    indices.push(points.length)
    points.push(a.map((x,k)=>x+(b[k]-x)*t))
  }
  trunk.splice(0,trunk.length,...points,...old.filter(p=>p[1]>last+.6*gap))
  return indices
}

// The heavy frame of an old, free-standing tree. A short trunk splits into a
// few limbs that leave low, run out nearly level and turn at every place
// where a leader once died. Foliage gathers in clouds around their ends.
// Returns polylines, parents first, and the clouds as [x,y,z,radius].
export function planLimbs(plan,H,r){
  const limbs=[],clouds=[]
  const start=r()*tau,lopsided=r()*tau,count=Math.round(r.range(...plan.limbs)),step=plan.stride*H
  const cloud=(p,size)=>clouds.push([p[0],p[1],p[2],size*H*r.range(.8,1.22)])
  function walk(from,p,heading,rise,length,lift,level){
    const points=[p],kink=plan.kink*(level>1?.8:1)
    let done=0,sign=r()<.5?-1:1,at=p,bend=heading
    while(done<length){
      const l=Math.min(length-done,step*(level>1?.7:1)*r.range(.6,1.35))
      // Alternate elbows give the zigzag, a slow lift turns the ends upward.
      const e=Math.max(done<.3*length?.1:-.3,rise+r.range(-kink,kink)*.55+lift*(done/length)**2)
      at=[at[0]+Math.cos(bend)*Math.cos(e)*l,Math.max(at[1]+Math.sin(e)*l,H*(.09+.05*level)),at[2]+Math.sin(bend)*Math.cos(e)*l]
      points.push(at);done+=l
      bend=heading+sign*kink*r.range(.35,1.1);sign=-sign
    }
    return limbs.push({from,points,level})-1
  }
  // The leader wanders and ends well below the top of the crown.
  const trunk=[[0,0,0]],lean=r.range(0,plan.lean),toward=r()*tau,top=r.range(...plan.leader)*H
  for(let y=plan.bole*H*.5;y<top;y+=step*r.range(.7,1.2)){
    const q=trunk.at(-1),w=y>plan.bole*H*1.1?plan.kink*.42*step:.005*H
    trunk.push([q[0]+lean*Math.cos(toward)*H*.05+r.range(-w,w),y,q[2]+lean*Math.sin(toward)*H*.05+r.range(-w,w)])
  }
  const forks=forkStations(trunk,plan,H,top,count,r)
  limbs.push({from:null,points:trunk,level:0})
  cloud(trunk.at(-1),plan.cloud)
  for(let i=0;i<count;i++){
    const t=i/(count-1),low=plan.bole*H*r.range(.85,1.15),y=low+(top*.93-low)*t**1.15
    let k=1
    for(let j=1;j<trunk.length-1;j++)if(Math.abs(trunk[j][1]-y)<Math.abs(trunk[k][1]-y))k=j
    if(forks)k=forks[i]
    const heading=start+i*2.399+r.range(-.45,.45),bias=1+plan.lopsided*Math.cos(heading-lopsided)
    const length=plan.reach*H*(1-.42*t**1.6)*bias*r.range(.78,1.16)
    const rise=plan.rise[0]+(plan.rise[1]-plan.rise[0])*t+r.range(-.1,.14)
    const id=walk([0,k],trunk[k],heading,rise,length,plan.lift*(1-.5*t),1),{points}=limbs[id]
    cloud(points.at(-1),plan.cloud*(1.05-.2*t))
    // Upper limbs vanish in their own leaves. The low ones stay bare inside.
    if(t>.28)for(let j=1;j<points.length-1;j++)if(j/points.length>.4)cloud(points[j],plan.cloud*.8)
    // Forks at the elbows, none close to the trunk.
    let side=r()<.5?-1:1
    for(let j=1;j<points.length-1;j++){
      if(j/points.length<.3||r()<plan.skip)continue
      const a=points[j],b=points[j+1],rest=length*(1-j/points.length)
      const kid=walk([id,j],a,Math.atan2(b[2]-a[2],b[0]-a[0])+side*r.range(.55,1.05),r.range(.12,.75),
        Math.max(.09*H,rest*r.range(.55,.95)+.03*H),plan.lift*.8,2)
      cloud(limbs[kid].points.at(-1),plan.cloud*r.range(.7,1))
      side=-side
    }
  }
  return {limbs,clouds}
}

// A field-grown crown: broader than high, a dome of overlapping clumps on a
// few heavy limbs. The clumps are spread over the dome first. The limbs then
// set out for them, and every clump left over is reached by a fork from the
// nearest wood that already leads its way.
export function planDome(plan,H,r){
  const limbs=[],clouds=[],used=new Set(),start=r()*tau,lopsided=r()*tau,step=plan.stride*H
  const count=Math.round(r.range(...plan.limbs)),top=r.range(...plan.leader)*H,middle=plan.middle*H
  // Low frequency swells keep the outline from being a half ball.
  const swell=[r()*tau,r()*tau,r()*tau]
  const radius=(a,e)=>1+plan.lopsided*Math.cos(a-lopsided)*Math.cos(e)+.05*Math.sin(2*a+swell[0]+2*e)+.05*Math.sin(3*a+swell[1]-3*e)+.05*Math.sin(5*e+swell[2])
  // The lower edge rises and falls around the tree.
  const skirt=(a,e)=>(plan.skirt??0)*H*(Math.sin(a+swell[0])+.8*Math.sin(2*a+swell[1])+.5*Math.sin(3*a+swell[2]))*Math.max(0,1-Math.max(0,e)/.7)
  const place=(a,e,part)=>{
    // The upper flanks of a lime recede towards a single leader. Keep
    // the long lower limbs at full reach while the shoulders draw in.
    const k=radius(a,e)*part,wide=k*(1-(plan.taper??0)*Math.max(0,Math.sin(e)))
    return [plan.reach*H*Math.cos(e)*Math.cos(a)*wide,middle+skirt(a,e)+(e>0?(H-middle-.55*plan.cloud*H)*Math.sin(e)**1.2:.62*middle*Math.sin(e))*k,plan.reach*H*Math.cos(e)*Math.sin(a)*wide]
  }
  // Bends sideways and up between two places. The first stretch still
  // follows the old direction, the last one lifts.
  function walk(from,p,q,level,out){
    // Low limbs of an old tree arch over, dip under their load and lift again
    // at the tip.
    const run=Math.hypot(q[0]-p[0],q[2]-p[2]),low=level===1?(plan.droop??0)*Math.max(0,Math.min(1,1.7-2.6*(q[1]-p[1])/run)):0
    if(low)q=[q[0],plan.lower?Math.max(.09*H,q[1]-.053*low*run):q[1]-.10*low*run,q[2]]
    const d=q.map((v,k)=>v-p[k]),length=Math.hypot(...d),n=Math.max(2,Math.round(length/step)),points=[p]
    const side=[-d[2],0,d[0]],l=Math.hypot(...side)||1,bend=r.range(-1,1)*(plan.sweep??.6),sag=level===1?-(.10+.14*Math.max(0,1-3*d[1]/length))*(1-Math.abs(d[1])/length):-.04
    for(let i=1;i<n;i++){
      const t=(i+r.range(-.3,.3))/n,arch=Math.sin(Math.PI*t),kick=plan.kink*step*r.range(-.34,.34)*Math.min(1,3*(1-t)),early=out?(.20+.25*(plan.climb??0))*length*t*(1-t)**2*2.2:0
      points.push([0,1,2].map(k=>p[k]+d[k]*t+side[k]/l*(kick+.10*bend*length*arch)+(out?out[k]*early:0)+(k===1?low*length*(.13*Math.sin(Math.PI*t**.72)-.15*Math.exp(-(((t-.78)/.15)**2)))+sag*length*arch*-1+r.range(-.18,.18)*plan.kink*step:0)))
    }
    points.push(q)
    return limbs.push({from,points,level})-1
  }
  const trunk=[[0,0,0]],lean=r.range(0,plan.lean),toward=r()*tau
  for(let y=plan.bole*H*.5;y<top;y+=step*r.range(.6,1)){
    const q=trunk.at(-1),w=(y>plan.bole*H*1.6?.022:.004)*H
    trunk.push([q[0]+lean*Math.cos(toward)*H*.03+r.range(-w,w),y,q[2]+lean*Math.sin(toward)*H*.03+r.range(-w,w)])
  }
  const forks=forkStations(trunk,plan,H,top,count,r)
  limbs.push({from:null,points:trunk,level:0})
  // Golden spiral over the dome, the rim a little below its middle.
  const aims=[],total=plan.clumps,low=Math.sin(plan.rim)
  for(let i=0;i<total;i++){
    const e=Math.asin(low+(.97-low)*(i+.5)/total)+r.range(-.08,.08),a=start+i*2.399963+r.range(-.2,.2)
    // Reserve room on the sunlit skirt for the oldest boughs. Otherwise
    // every primary seeks a rising target, leaving low clouds to weak forks.
    if(i<plan.lower){
      const d=plan.reach*H*r.range(.62,.83)*radius(a,e)
      aims.push({p:[Math.cos(a)*d,H*r.range(...(plan.lowerRange??[.12,.19]))+.35*skirt(a,e),Math.sin(a)*d],a,e,low:true})
    }else aims.push({p:place(a,e,r.range(.74,.90)),a,e})
  }
  for(let i=0;i<plan.inner;i++){const a=start+1+i*2.4;const e=i?r.range(.6,1.2):1.45;aims.push({p:place(a,e,i?r.range(.50,.72):.58),a,e:.6,inner:true})}
  // Close the widest notches, including the shoulders on dense domes.
  const from=plan.fillRim??.45
  for(let k=0;k<(plan.fill??0);k++){
    let best=null,most=1.05*plan.cloud*H
    for(let i=0;i<90;i++){
      const e=from+(1.5-from)*(i+.5)/90,a=start+i*2.399963,p=place(a,e,.80)
      const gap=Math.min(...aims.map(o=>Math.hypot(o.p[0]-p[0],o.p[1]-p[1],o.p[2]-p[2])))
      if(gap>most){most=gap;best={p,a,e}}
    }
    if(!best)break
    aims.push(best)
  }
  const free=new Set(aims),owner=[-1]
  // A bough of leaves lies along its limb and is flatter than it is long. Each
  // one knows its limb: neighbours on other limbs keep their distance.
  const take=(aim,scale,limb)=>{free.delete(aim);
    // No clump stands out of the dome.
    const size=plan.cloud*H*r.range(1-(plan.spread??.16),1+(plan.spread??.16))*scale,out=Math.min(.98,Math.hypot(aim.p[0],aim.p[2])/(1.08*plan.reach*H))
    aim.p[1]=Math.min(aim.p[1],middle+(H-middle)*Math.sqrt(1-out*out)-.8*size)
    clouds.push([...aim.p,size,limb,Math.atan2(aim.p[2],aim.p[0])+r.range(-.5,.5)])
  }
  for(let i=0;i<count;i++){
    // Low limbs run out, high ones climb. Each picks the clump that suits.
    const t=i/(count-1),heading=start+i*2.399963+r.range(-.3,.3),rise=.06+(plan.climb??0)*.35*(1-t)+.95*t**1.3
    let best=aims[i]?.low?aims[i]:null,cost=best?-1:1e9
    for(const aim of free){
      if(aim.inner)continue
      const turn=Math.abs(Math.atan2(Math.sin(aim.a-heading),Math.cos(aim.a-heading))),c=turn+1.6*Math.abs(aim.e-rise)
      if(c<cost){cost=c;best=aim}
    }
    // A small crown can have fewer clumps than the limbs it was given.
    if(!best)break
    const y=plan.bole*H*r.range(.9,1.15)+(top*.96-plan.bole*H)*t
    let k=1
    for(let j=1;j<trunk.length;j++)if(Math.abs(trunk[j][1]-y)<Math.abs(trunk[k][1]-y))k=j
    if(forks)k=forks[i]
    const e=(.25+.75*t)*(plan.steep??1)+(plan.climb??0)*(1-t)
    take(best,1,i);owner[limbs.length]=i;walk([0,k],trunk[k],best.p,1,[Math.cos(best.a)*Math.cos(e),Math.sin(e),Math.sin(best.a)*Math.cos(e)])
  }
  // Nearest clumps first, so that later forks can start from earlier ones.
  while(free.size){
    let pick=null,at=null,cost=1e9
    for(const aim of free)limbs.forEach(({points,level},id)=>{
      if(forks&&!level)return
      for(let j=level===1?2:1;j<points.length-(level?1:0);j++){
        const p=points[j],b=points[Math.min(points.length-1,j+1)],a=points[j-1],d=aim.p.map((v,k)=>v-p[k]),l=Math.hypot(...d)
        const along=[0,1,2].reduce((s,k)=>s+d[k]*(b[k]-a[k]),0)/(l*Math.hypot(b[0]-a[0],b[1]-a[1],b[2]-a[2])||1)
        const c=l*(1.45-.6*along)+(level?0:.10*H)+.02*H*level+(used.has(id*64+j)?.09*H:0)+.5*H*Math.max(0,.35-along)+1.2*H*Math.max(0,-along)
          // Nothing turns back towards the stem, least of all downwards.
          +(level?.8*H*Math.max(0,-(d[0]*p[0]+d[2]*p[2])/(l*Math.hypot(p[0],p[2])||1)-.1)*(d[1]<0?2:1):0)
        if(c<cost){cost=c;pick=aim;at=[id,j]}
      }
    })
    if(!at){at=[0,trunk.length-1];pick=free.values().next().value}
    used.add(at[0]*64+at[1])
    const parent=limbs[at[0]],p=parent.points[at[1]],a=parent.points[at[1]-1],d=p.map((v,k)=>v-a[k]),l=Math.hypot(...d)
    const limb=owner[limbs.length]=at[0]?owner[at[0]]:count+limbs.length
    take(pick,pick.inner?.9:1,limb);walk(at,p,pick.p,Math.min(3,parent.level+1),d.map(v=>v/l))
  }
  // Leaves also stand on small branches along the limbs, inside the crown.
  for(const [id,{points,level}] of limbs.entries())if(level===1||level===2)for(let i=1;i<points.length-1;i++){
    if(r()>(plan.along??0))continue
    const p=points[i],a=r()*tau,size=plan.cloud*H*r.range(.42,.72),out=size*r.range(.5,.9)
    if(Math.hypot(p[0],p[2])>.10*H)clouds.push([p[0]+Math.cos(a)*out,p[1]+size*r.range(.1,.7),p[2]+Math.sin(a)*out,size,owner[id],a])
  }
  // Time has worn the elbows down. Forks move along with their parent.
  for(const l of limbs){
    if(l.from)l.points[0]=limbs[l.from[0]].points[l.from[1]]
    const old=l.points.map(p=>p.slice())
    for(let i=1;i<old.length-1;i++)l.points[i]=old[i].map((v,k)=>v*.74+.13*(old[i-1][k]+old[i+1][k]))
  }
  return {limbs,clouds}
}

// A tree that grew up among others carries the same kind of crown on a long,
// clean stem. Everything but the foot moves up, and the new stem wanders a
// little on its way. stem in tree heights.
export function raise(plan,stem,H,r){
  if(!stem)return plan
  const up=stem*H,trunk=plan.limbs[0].points,parts=Math.max(2,Math.round(stem/.09)),[x,,z]=trunk[1],old=trunk.length
  // Forks share their place with the parent.
  for(const p of new Set(plan.limbs.flatMap(l=>l.points)))if(p!==trunk[0])p[1]+=up
  for(const c of plan.clouds)c[1]+=up
  const added=[]
  for(let i=1;i<parts;i++){const t=i/parts,w=.004*H;added.push([x*t+r.range(-w,w),trunk[1][1]*t,z*t+r.range(-w,w)])}
  trunk.splice(1,0,...added)
  // Limbs remember where on the stem they start.
  for(const l of plan.limbs)if(l.from&&l.from[0]===0&&l.from[1]>0)l.from=[0,l.from[1]+added.length]
  return plan
}

// One inside a cloud, falling to nothing just outside its lumpy surface.
// Boughs end in twigs of every length, not in a smooth skin.
const torn=(x,y,z)=>Math.sin(3.9*x+1.7*Math.sin(2.3*z+y))*Math.sin(3.6*z+1.5*Math.sin(2.7*y+x))+.6*Math.sin(8.3*x+2*Math.sin(5.1*y))*Math.sin(7.9*z+2*Math.sin(6.3*x))*Math.sin(6.1*y+z)
export function cloudRoom(clouds,{flat,long=1,gap=0,ragged=.22,layers=0},r){
  const waves=clouds.map(()=>[r()*tau,r()*tau,r()*tau])
  const turn=clouds.map(c=>[Math.cos(c[5]??0),Math.sin(c[5]??0)]),drift=[r()*tau,r()*tau,r()*tau]
  // This runs for every bud of every year: a grid tells which clouds are near.
  const cell=.8,near=new Map(),none=[],cloud=clouds.map(([a,b,c,size,limb],i)=>({a,b:b+.18*size,c,size,limb,cos:turn[i][0],sin:turn[i][1],w:waves[i],most:1.9*size*size}))
  const key=(i,j,k)=>(i+512)*1048576+(j+512)*1024+k+512,at=v=>Math.floor(v/cell)
  cloud.forEach((o,i)=>{
    const wide=1.379*o.size*Math.max(long,1),high=1.379*o.size*flat
    for(let u=at(o.a-wide);u<=at(o.a+wide);u++)for(let v=at(o.b-high);v<=at(o.b+high);v++)for(let w=at(o.c-wide);w<=at(o.c+wide);w++){
      const k=key(u,v,w)
      near.has(k)?near.get(k).push(o):near.set(k,[o])
    }
  })
  const flatten=1/flat,lengthen=1/long,narrow=Math.sqrt(long)
  return (x,y,z)=>{
    // The two best places on different limbs.
    let best=0,limb=-9,other=0,tear=NaN
    for(const o of near.get(key(at(x),at(y),at(z)))??none){
      const {size}=o,X=x-o.a,Z=z-o.c,dx=(X*o.cos+Z*o.sin)*lengthen,dy=(y-o.b)*flatten,dz=(Z*o.cos-X*o.sin)*narrow,d=dx*dx+dy*dy+dz*dz
      if(d>o.most)continue
      if(tear!==tear)tear=ragged*torn(x,y,z)
      const {w}=o,lump=1.02*(1+.11*(Math.sin(3.1*dx/size+w[0])+Math.sin(3.4*dy/size+w[1])+Math.sin(3.3*dz/size+w[2]))+tear)
      const v=lump-Math.sqrt(d)/size
      if(v<=0)continue
      if(o.limb===limb)best=Math.max(best,v)
      else if(v>best){other=best;best=v;limb=o.limb}
      else other=Math.max(other,v)
    }
    if(!best)return 0
    // Beeches hold their leaves in tiers with air in between.
    if(layers)best*=1-layers*Math.max(0,Math.sin(5.2*(y-.16*Math.hypot(x,z))+1.5*Math.sin(.7*x+drift[0])+1.5*Math.sin(.8*z+drift[1])))
    // Between two limbs runs a gap, wide in places and closed in others.
    const wide=gap*Math.max(0,.55+.8*Math.sin(.9*x+drift[0]+.5*y)*Math.sin(.8*z+drift[1])+.5*Math.sin(.7*y+drift[2]))
    return Math.min(1,best/.2)*(other>0&&wide>0?Math.min(1,Math.max(0,(best-other)/wide-.5)*2):1)
  }
}
