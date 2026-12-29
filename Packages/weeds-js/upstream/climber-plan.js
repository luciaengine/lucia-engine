import {MathUtils,Vector3} from 'three'
import {random,cellSeed,finite,positive,unit} from './seed.js'
import {climberProfiles} from './species.js'
import {climberSupport} from './climber-support.js'

const {lerp,clamp}=MathUtils
const vec=(...a)=>new Vector3(...a),normal=vec(0,0,1)
const cross=d=>vec(-d.y,d.x,0)
const along=(p,d,s)=>p.clone().addScaledVector(d,s)

// Keep the supplied corners within a short, bounded turning radius. Resample
// by distance so a long lintel and a short jamb share the same internode pitch.
export function sampleClimberPath(path,spacing=.09){
  positive(spacing,'spacing')
  if(!Array.isArray(path)||path.length<2)throw new TypeError('path needs at least two [x, y] points')
  const points=[]
  for(const p of path){
    if(!Array.isArray(p)||p.length!==2)throw new TypeError('path points must be [x, y] in wall meters')
    const v=vec(finite(p[0],'path.x'),finite(p[1],'path.y'),0)
    if(!points.length||v.distanceToSquared(points.at(-1))>1e-10)points.push(v)
  }
  if(points.length<2)throw new RangeError('path must have nonzero length')
  const line=[points[0]]
  for(let i=1;i<points.length-1;i++){
    const p=points[i],a=points[i-1].clone().sub(p),b=points[i+1].clone().sub(p)
    const r=Math.min(.23,.36*a.length(),.36*b.length())
    a.normalize();b.normalize()
    if(a.dot(b)>.9995)throw new RangeError('path may not double back at a single point')
    const left=along(p,a,r),right=along(p,b,r)
    for(let n=0;n<=6;n++){
      const t=n/6
      line.push(left.clone().lerp(p,t).lerp(p.clone().lerp(right,t),t))
    }
  }
  line.push(points.at(-1))
  const arc=[0]
  for(let i=1;i<line.length;i++)arc.push(arc.at(-1)+line[i].distanceTo(line[i-1]))
  const length=arc.at(-1),count=Math.max(2,Math.ceil(length/spacing))
  if(count>768)throw new RangeError('Split long climbing paths into shorter plants')
  const samples=[]
  for(let i=0,k=1;i<=count;i++){
    const s=i*length/count
    while(k<arc.length-1&&arc[k]<s)k++
    samples.push(line[k-1].clone().lerp(line[k],(s-arc[k-1])/(arc[k]-arc[k-1])))
  }
  samples[0].copy(points[0]);samples[count].copy(points.at(-1))
  return {length,samples}
}

function guide(name,profile,s){
  const h=profile.height
  if(s.wall)return [[-.28,-.73],[-.086,0],[.103,s.height*.46],[-.08,s.height],[.06,s.end],[.19,s.end+Math.min(.89,.7*s.height)]]
  if(s.corner)return [[-.94,0],[-.69,.55],[-.44,1.31],[.47,1.62],[.826,h]]
  if(s.pole){
    const sweep=name==='honeysuckle'?Math.PI*2*h/.524:3.98
    return [[0,0],[s.radius*sweep,h]]
  }
  if(name==='houseVine')return [[0,0],[-.045,.64],[.08,1.56],[.19,2.1],[.62,2.24],[2.43,2.24]]
  if(name==='virginiaCreeper')return [[0,0],[.12,.52],[-.21,1.22],[-.17,1.68],[.24,2.38]]
  return [[0,0],[-.07,h*.223],[.13,h*.50],[.02,h*.818],[.17,h]]
}

// Only an obstructed guide needs a search. Use the same signed distances
// for the detour and its stem capsules. Keep the two original end anchors.
function detour(a,b,spacing,r,s){
  const pad=r+.012
  const length=a.distanceTo(b)
  if(s.room(a)<r||s.room(b)<r||length<.001)throw new RangeError('Climber endpoints must clear the opening')
  const dir=b.clone().sub(a).normalize(),side=cross(dir)
  const rows=clamp(Math.ceil(length/Math.max(.052,spacing*.665)),4,100),step=length/rows
  const half=Math.min(48,Math.ceil(2.4/step)),width=2*half+1
  const limit=width*(rows+1),prev=new Int32Array(limit).fill(-1)
  const at=k=>along(along(a,dir,Math.floor(k/width)*step),side,((k%width)-half)*step)
  const start=half,end=width*rows+half,queue=[start]
  prev[start]=start
  for(let i=0;i<queue.length&&prev[end]===-1;i++){
    const k=queue[i],p=at(k)
    for(const d of [width,width+1,width-1,1,-1,1-width,-1-width,-width]){
      const next=k+d
      if(next<0||next>=limit||prev[next]!==-1||Math.abs(k%width-next%width)>1)continue
      const q=at(next)
      if(s.room(q)<(next===end?r:pad+step*.77))continue
      if(!s.fits(p,q,r))continue
      prev[next]=k;queue.push(next)
    }
  }
  if(prev[end]===-1)throw new RangeError('No route around opening. Add a guide point outside the mask.')
  const route=[]
  for(let i=end;i!==start;i=prev[i])route.push(at(i))
  route.push(a);route.reverse()
  const corners=[a]
  for(let i=0;i<route.length-1;){
    let j=route.length-1
    while(j>i+1&&!s.fits(route[i],route[j],pad+step*.67))j--
    corners.push(route[j]);i=j
  }
  return corners.slice(1).map(p=>[p.x,p.y])
}

function skeleton(name,profile,s,options){
  const {seed=0,variant=0}=options
  const {girth,attachment}=profile
  const spread=finite(options.spread??profile.fan,'spread')
  if(spread<0||spread>3)throw new RangeError('spread must be in [0,3] metres')
  const wander=unit(options.wander??.52,'wander')
  const drape=unit(options.drape??(s.wall?.74:.29),'drape')
  const spacing=positive(options.internode??profile.internode,'internode')
  const path=options.path??guide(name,profile,s)
  let {length,samples}=sampleClimberPath(path,spacing)
  const grounded=!s.wall&&path[0][1]===0&&path.every(p=>p[1]>=0)
  if(options.clearanceAt){
    // Leave the rest of a painted route intact when a single leg is blocked.
    const routed=[path[0]],pad=girth*1.1
    for(let i=1;i<path.length;i++){
      const a=vec(...path[i-1]),b=vec(...path[i])
      if(a.distanceToSquared(b)<=1e-10)continue
      if(s.fits(a,b,pad))routed.push(path[i])
      else routed.push(...detour(a,b,spacing,pad,s))
    }
    const route=sampleClimberPath(routed,spacing)
    length=route.length;samples=route.samples
  }
  const salt=cellSeed(seed,variant,7519)
  const phase=random(salt)()*Math.PI*2
  const grape=name==='houseVine',twining=attachment==='twining',clinging=attachment==='pads'||attachment==='rootlets'
  const main=[],branches=[main]
  let total=0,timeMax=0
  function node(branch,q,r,grip,priority,key,delay,air=0){
    if(++total>6400)throw new RangeError('Split dense climbing paths into shorter plants')
    const lift=r+.004+grip+air
    const site=s.frame(q,lift)
    const previous=branch.at(-1)
    const time=previous?previous.time+site.p.distanceTo(previous.p)+delay:0
    const point={...site,q,r,lift,priority,key,time,air}
    timeMax=Math.max(time,timeMax)
    branch.push(point)
    return point
  }
  const n=samples.length-1
  for(let i=0;i<=n;i++){
    const f=i/n,p=samples[i]
    const axis=samples[Math.min(i+1,n)].clone().sub(samples[Math.max(i-1,0)]).normalize()
    const wave=wander*(.044*Math.sin(i*.65+phase)+.014*Math.sin(i*1.38+phase*.28))
    const roll=twining&&!s.pole?i*1.29+phase:0
    const ripple=s.pole?.22:1
    const offset=i&&i<n?(wave+(roll?.023*Math.sin(roll):0))*ripple:0
    let q=along(p,cross(axis),offset)
    const r=girth*(.128+.872*(1-f)**1.37)
    if(options.clearanceAt){
      const legal=q=>s.room(q)>=r*1.1&&(!i||s.fits(main.at(-1).q,q,main.at(-1).r*1.1))
      if(!legal(q))q=p
      if(!legal(q))throw new RangeError('Guide touches opening. Leave more space around the edge.')
    }
    const grip=roll?.028+.019*Math.cos(roll):.002*(1+Math.cos(i*.72+phase))
    node(main,q,r,grip,0,i,0)
  }

  // Allocate branches before any leaves. Every lateral gets a private
  // random stream and a stable density threshold inherited by its children.
  function branchFrom(parent,i,rank,side,rng,key){
    const base=parent[i],frac=i/(parent.length-1)
    const axis=parent[i+1].q.clone().sub(parent[i-1].q).normalize()
    const width=spread*(rank===1?1:.431)*(.57+.70*rng())*(.672+.328*Math.sin(Math.PI*frac))
    const above=s.wall&&base.q.y>s.height-.172&&base.q.y<s.end+.16
    const trailing=rng()<drape*(above?.88:rank===2?.37:.17)&&!s.pole
    const span=width*(trailing?1.39:1)
    if(span<.032)return
    const count=clamp(Math.ceil(span/(spacing*(rank===1?.905:.81))),2,23)
    const priority=Math.max(base.priority,(.047+1.073*rng())*(rank===1?1:1.55))
    const stemRadius=Math.min(base.r*.79,girth*(rank===1?.481:.226))
    const branch=[{...base,r:stemRadius,priority}]
    const vector=cross(axis).multiplyScalar(side).addScaledVector(axis,(rank===1?.22:.04)+rng()*.96)
    vector.y+=grape?.683:clinging?.154:.352
    vector.normalize()
    let turn=(rng()-.5)*.303
    const bias=side*(rng()-.49)*.13,phase=rng()*6.28
    for(let j=1;j<=count;j++){
      const prev=branch.at(-1),f=j/count
      turn=turn*.61+bias+wander*((rng()-.5)*.83+.224*Math.cos(j*.88+phase))
      vector.applyAxisAngle(normal,clamp(turn,-.66,.66))
      if(trailing)vector.y+=((base.q.y>s.end&&s.wall)?1:-1)*(.23+.81*f)
      else if(!s.pole)vector.y+=.051
      if(s.pole)vector.x*=.57
      vector.normalize()
      const r=stemRadius*(1-.83*f)
      let q
      for(const angle of [0,.54,-.54,.99,-.99,1.45,-1.45]){
        const d=vector.clone().applyAxisAngle(normal,side*angle)
        const candidate=along(prev.q,d,span/count)
        if(grounded&&candidate.y<r+.01)continue
        if(!s.fits(prev.q,candidate,prev.r*1.12))continue
        vector.copy(d);q=candidate;break
      }
      if(!q)break
      const reach=clinging?.016:grape?.068:.049
      const air=s.pole?Math.min(.37,width*.397)*Math.sin(f*1.77)*f:
        trailing?(.055+.114*width)*Math.sin(f*2.08)*f:0
      const grip=lerp(base.lift-base.r-.004,reach*(.62+.38*Math.cos(phase+j)),f)
      node(branch,q,r,grip,priority,cellSeed(key,j,rank),j===1?.036:0,air)
    }
    if(branch.length<2)return
    branches.push(branch)
    if(rank===1&&branch.length>3){
      for(let j=2;j<branch.length-1;j+=2){
        const id=cellSeed(key,j,734),local=random(id)
        if(local()<(clinging?.67:.356))branchFrom(branch,j,2,local()>.5?1:-1,local,id)
      }
    }
  }
  for(let i=1;i<n&&spread>0;i++){
    const key=cellSeed(salt,i,129),rng=random(key)
    if(grape&&i*spacing<Math.min(.94,.41*length))continue
    if(rng()<(clinging?.172:.287))continue
    branchFrom(main,i,1,i%2?1:-1,rng,key)
  }
  // Normalize over the complete skeleton, including currently sparse
  // sites. Density edits never move or retime an existing bud.
  const scale=.856/Math.max(.001,timeMax)
  for(const branch of branches)for(const p of branch)p.t=p.time*scale
  return {branches,length,salt,grounded}
}

// A small spatial grid thins overlapping leaf centres once. Keep useful
// overlap at the margins, including a separate, raised layer of young leaves.
function canopy(name,profile,s,layout,options,density){
  const grape=name==='houseVine',flowers=profile.blooms,twining=name==='honeysuckle'
  const clinging=profile.attachment==='rootlets'||profile.attachment==='pads'
  const {branches,length,salt}=layout
  const leaves=[],bunches=[],heads=[],buds=[],fasteners=[]
  const unitSize=profile.leaf
  const local=options.densityAt
  if(local!=null&&typeof local!=='function')throw new TypeError('densityAt must be a function')
  for(const branch of branches){
    const main=branch===branches[0],last=branch.length-1
    for(let i=1;i<=last;i++){
      const site=branch[i],{p,q,n,key,t,priority}=site
      if(priority>density||!density)continue
      const coverage=local?density*unit(local(q.x,q.y),'densityAt result'):density
      if(!coverage)continue
      const rng=random(cellSeed(salt,key,572))
      if(grape&&main&&i/last<Math.min(.41,.94/length))continue
      const d=branch[Math.min(i+1,last)].q.clone().sub(branch[i-1].q).normalize()
      const a=i%2?1:-1
      const end=i===last
      function bud(sign,ratio,extra){
        const id=cellSeed(key,sign,extra?165:27),draw=random(cellSeed(salt,id,39))
        const cost=Math.max(site.priority,(extra?.93+.98*draw():.035+1.018*draw()))
        if(cost>coverage)return
        const reach=Math.min(s.room(q),s.wall?s.end+s.height-q.y:Infinity)
        let size=Math.min(reach/1.76,unitSize*ratio*(.792+.428*draw())*(1-.23*(i/last)**6))
        if(layout.grounded)size=Math.min(size,q.y*.646)
        if(size<unitSize*.293||options.allowAt&&!s.inside(q,size*1.54))return
        const v=cross(d).multiplyScalar(sign).addScaledVector(d,extra?.94:draw()*.808-.294)
        v.applyAxisAngle(normal,(draw()-.5)*.81)
        const aim=site.u.clone().multiplyScalar(v.x).addScaledVector(site.v,v.y)
        if(!s.pole||main)aim.y-=.246+draw()*.406
        if(site.air>0)aim.y-=.62
        aim.addScaledVector(n,-aim.dot(n)).normalize()
        if(aim.lengthSq()<.5)aim.copy(site.u)
        const lift=.118+draw()*.326
        aim.addScaledVector(n,lift).normalize()
        const tip=along(p,aim,size*(twining?.161:.265)).addScaledVector(n,size*(.136+.326*draw()))
        s.constrain(tip,site)
        const center=along(tip,aim,size*.433)
        const tone=clamp(.065+.486*draw()+.254*(i/last)**3+.22*t,0,1)
        const twist=(draw()-.5)*(twining?1.67:1.04)
        buds.push({base:p,site,aim,tip,size,twist,tone,center,cost,id,birth:t+.012+.015*draw()})
      }
      bud(a,main?1:.944,false)
      if(flowers)bud(-a,.931,false)
      else if(end||rng()<.488)bud(-a,.84,true)
      if(!twining&&main&&!end&&i%2===1&&s.inside(q,clinging?.078:.123)&&site.air<.01){
        fasteners.push({site,d,sign:a,spin:rng()*6.28})
      }
      if(grape&&site.n.y<.5&&!main&&i===1&&rng()<.686&&p.y>.34&&s.inside(q,.321)){
        const top=along(p,n,.08).add(vec(.038*(rng()-.5),-.048,0))
        bunches.push({base:p,top,size:.79+.35*rng(),birth:t+.044,spin:rng()*6.28,site})
      }
      if(flowers&&end&&(main||rng()<.76)&&s.inside(q,.219)&&p.y>.21){
        const top=along(p,n,.084).add(vec(.038*(rng()-.5),.041+.042*rng(),0))
        heads.push({site,top,size:.84+.29*rng(),birth:t+.073,spin:rng()*6.28})
      }
    }
  }
  const grid=new Map(),cell=unitSize*.69
  const key=(x,y,z)=>Math.imul(x,73856093)^Math.imul(y,19349663)^Math.imul(z,83492791)
  buds.sort((a,b)=>a.cost-b.cost||a.id-b.id)
  candidate:for(const leaf of buds){
    const p=leaf.center,x=Math.floor(p.x/cell),y=Math.floor(p.y/cell),z=Math.floor(p.z/cell)
    for(let a=x-1;a<=x+1;a++)for(let b=y-1;b<=y+1;b++)for(let c=z-1;c<=z+1;c++){
      const nearby=grid.get(key(a,b,c))
      if(!nearby)continue
      for(const other of nearby){
        if(p.distanceToSquared(other.center)<((other.size+leaf.size)*.215)**2)continue candidate
      }
    }
    const k=key(x,y,z)
    if(!grid.has(k))grid.set(k,[])
    grid.get(k).push(leaf)
    leaves.push(leaf)
  }
  return {leaves,bunches,heads,fasteners}
}

function bend(branch,s){
  const out=[branch[0]]
  for(let i=1;i<branch.length;i++){
    const a=branch[i-1],b=branch[i]
    for(const {q,t} of s.cuts(a.q,b.q)){
      const site=s.frame(q,lerp(a.lift,b.lift,t))
      out.push({...site,q,r:lerp(a.r,b.r,t),t:lerp(a.t,b.t,t)})
    }
    out.push(b)
  }
  return out
}

export function trainClimber(name,options){
  const profile=climberProfiles[name]
  const density=finite(options.density??1,'density')
  if(density<0||density>2)throw new RangeError('density must be in [0,2]')
  const s=climberSupport(options,positive(options.height??profile.height,'height')/profile.height)
  const plan=skeleton(name,profile,s,options)
  const sites=canopy(name,profile,s,plan,options,density)
  const branches=plan.branches.filter((b,i)=>!i||b[0].priority<=density).map(b=>bend(b,s))
  return {branches,...sites,length:plan.length,support:s}
}
