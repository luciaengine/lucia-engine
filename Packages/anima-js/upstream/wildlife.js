import { animalActivity } from './ecology.js'
import { makeHerding } from './herding.js'
import { makeFarmCare } from './farm-care.js'
import { grow, pivotRadius, departure, departureSpan, strideLength, foxFlight, otterMealSeconds, sleepCycle, restTempo } from './wildlife-gaits.js'
import { wildlifeProfiles } from './life-profiles.js'
import { birdGait, hitchRise, hopSpeed } from './bird-hops.js'
import { clamp, d2, distance, wrap, point, patchRecord, spatialIndex, liveSite } from './wildlife-sites.js'
export { wildlifeProfiles } from './life-profiles.js'
export { marginPatches } from './wildlife-sites.js'

const tick=1/30, tau=2*Math.PI
const {cos,sin,atan2,hypot,sqrt,min,max}=Math
const safeStates=new Set(['shelter','hidden','sleep','withdraw','carried'])
const pursuits=new Set(['stalk','pursue','dive','pounce','tongue','peck','snap','bite','snatch','dabble'])
const airborne=p=>p.air&&!p.water&&p.escape==='flush'
const maxLog=192
function positive(n,label) {
  if(!(n>0&&Number.isFinite(n))) throw new RangeError('Expected positive '+label)
  return n
}
function unique(map,id) {
  if(!((typeof id==='string'&&id.length>0)||Number.isSafeInteger(id))||map.has(id))
    throw new RangeError('Expected distinct ids')
}
const monthOf=site=>site.month??({spring:5,summer:7,autumn:9,winter:1})[site.season??'summer']
const inBreedWindow=(month,from,to)=>from<=to?month>=from&&month<=to:month>=from||month<=to
const bodyCover=a=>a.hidden||a.captor!=null
const habitatAt=p=>p.submerged?-0.12:p.aloft||p.air&&p.kind!=='bird'&&p.escape==='flush'?p.air:0
function newSeed(value) {
  let n=value|0
  return ()=>{n=(Math.imul(n,1664525)+1013904223)>>>0;return n/4294967296}
}

// No Three.js objects or GLBs are required. Actors persist between draws.
// Fixed 30 Hz integration, staggered attention and a separate biological
// clock let a host accelerate a season without speeding up a wingbeat.
// Site values that drift a little every frame.
const slowSite=new Set(['hour','sunrise','sunset','moisture'])

export function createWildlife(options={}) {
  const {
    seed=1982, limit=256, population={}, patches:initialPatches=[],animals:initial=[],
    near=7,far=26,needRate=1,calm=0,spread=1,immigration=16,environmentAt,canSee,walkable,climbAt,profiles={},
    bounds={minX:-8,maxX:8,minZ:-8,maxZ:8}
  }=options
  const {minX,maxX,minZ,maxZ}=bounds
  if(!Number.isInteger(seed)||!Number.isSafeInteger(limit)||limit<1||!(near>=0&&far>=near)||
    !Number.isFinite(minX+minZ+maxX+maxZ)||minX>=maxX||minZ>=maxZ) throw new RangeError('Invalid wildlife world')
  positive(immigration,'immigration period')
  if(!(needRate>=0&&Number.isFinite(needRate))) throw new RangeError('Invalid need rate')
  if(!(calm>=0&&calm<=1)) throw new RangeError('Invalid calm')
  if(!(spread>=1&&spread<=6)) throw new RangeError('Invalid spread')
  const rules={...wildlifeProfiles}
  function checkKey(key) {
    if(!Object.hasOwn(wildlifeProfiles,key)) throw new RangeError('Unknown regional animal '+key)
    return rules[key]
  }
  for(const [key,changes] of Object.entries(profiles)) {
    const p={...checkKey(key),...changes,key}
    for(const field of ['speed','dash','vision','alarm','reach','hit']) positive(p[field],key+' '+field)
    if(p.calm!=null&&!(p.calm>=0&&p.calm<=1)) throw new RangeError('Invalid '+key+' calm')
    if(p.spread!=null&&!(p.spread>=1&&p.spread<=6)) throw new RangeError('Invalid '+key+' spread')
    for(const prey of p.prey) checkKey(prey)
    rules[key]=Object.freeze(p)
  }
  const quotas=Object.entries(population)
  for(const [key,n] of quotas) {
    checkKey(key)
    if(!Number.isSafeInteger(n)||n<0) throw new RangeError('Invalid population target')
  }
  const random=newSeed(seed),actors=[],patches=[],events=[],byId=new Map(),places=new Map(),residents=new Map()
  const grid=spatialIndex(),land=spatialIndex(2.6),calendar=new Map(),history=new WeakMap(),ancestry=new WeakMap()
  const stats={ticks:0,moves:0,decisions:0,neighbors:0,near:0,middle:0,far:0,hidden:0,births:0,arrivals:0,departures:0,catches:0}
  let clock=0,steps=0,remainder=0,serial=0,ordinal=0,patchID=0,lastRain=-Infinity,nextArrival=0
  let site={biome:'meadow',hour:14,season:'summer',weather:'sun',...options.site}
  let weather=site,players=[],eye=null
  animalActivity('blackbird',site)
  if(site.weather==='rain') lastRain=0
  function report(type,a,other,extra) {
    if(events.length===maxLog) events.shift()
    events.push({time:clock,type,actor:a.id,key:a.key,...(other?{target:other.id,other:other.key}:{}),...extra})
  }
  function siteAt(a){
    const local=environmentAt?.(a.x,a.z,clock)
    return local?{...weather,...local}:weather
  }
  function status(a,conditions=siteAt(a)){
    const key=a.key
    if(conditions!==weather)return animalActivity(key,conditions)
    let entry=calendar.get(key)
    if(!entry) {entry=animalActivity(key,weather);calendar.set(key,entry)}
    return entry
  }
  function setSite(changes) {
    const changed=Object.keys(changes).filter(key=>changes[key]!==site[key])
    if(!changed.length) return
    const next={...site,...changes}
    // A running clock or drying ground only matters once it changes who is up.
    const gradual=changed.every(key=>slowSite.has(key))
    animalActivity('blackbird',next)
    site=next
    weather=site
    calendar.clear()
    if(site.weather==='rain') lastRain=clock
    for(const a of actors) if(!gradual||status(a).active!==a.active) {a.nextThink=clock;a.wake=true}
  }
  function addPatch(input) {
    if(input.id==null)while(places.has('site-'+(patchID+1)))patchID++
    const patch=patchRecord(input,++patchID)
    unique(places,patch.id)
    places.set(patch.id,patch)
    patches.push(patch)
    land.insert(patch)
    return patch
  }
  function updatePatch(id,changes) {
    const patch=places.get(id)
    if(!patch) throw new RangeError('Unknown patch')
    const next={...patch,...changes,id}
    // A smaller capacity keeps only what fits.
    if(changes.amount===undefined) next.amount=min(patch.amount,next.capacity)
    const record=patchRecord(next)
    Object.assign(patch,record)
    if('x' in changes||'z' in changes) { land.clear();for(const p of patches) land.insert(p) }
    return patch
  }
  function removePatch(id) {
    const patch=places.get(id)
    if(!patch) return false
    places.delete(id)
    patches.splice(patches.indexOf(patch),1)
    land.clear()
    for(const p of patches) land.insert(p)
    for(const a of actors) if(a.patch===id) {
      a.patch=null;a.until=clock;a.nextThink=clock;a.wake=true
      if(a.climb?.patch===patch) {
        a.hidden=false
        goal(a,a.returnX,a.returnZ,0)
        if(a.state==='flee'||a.state==='hidden')state(a,'return',4.5)
      }
    }
    return true
  }
  for(const item of initialPatches) addPatch(item)
  function safeX(x){return clamp(x,minX,maxX)}
  function safeZ(z){return clamp(z,minZ,maxZ)}
  function goal(a,x,z,y=0,keepClimb=false) {
    if(a.climb&&!keepClimb) {
      if(a.climb.stage==='approach')a.climb=null
      else a.climb.depart=true
    }
    a.gx=safeX(x);a.gz=safeZ(z);a.gy=y
  }
  function stay(a){goal(a,a.x,a.z,a.y,a.climb?.stage==='perch'&&!a.climb.depart)}
  function state(a,name,seconds=0) {
    if(a.state!==name) {
      if(a.state==='feed'&&a.onFlower){a.flowerOffAt=clock;a.onFlower=false}
      a.since=clock
      a.state=name
      if(name!=='display'&&name!=='suckle')a.face=null
    }
    a.until=clock+seconds
  }
  const herding=makeHerding({byId,rules,bounds,goal,stay,state,report})
  const farm=makeFarmCare({rules,byId,places,grid,nearest,goal,stay,state,report,leaderFor})
  function inherit(a,parent){
    const p=rules[a.key],q=rules[parent?.key]
    if(a.adultKey||!p.juvenile||!q||q.juvenile||q.young!==a.key||q.family!==p.family)return
    if(!q.sex||q.sex===a.sex)a.adultKey=parent.key
  }
  function spawn(input,event='arrive') {
    const p=checkKey(input.key)
    if(actors.length>=limit) return null
    while(byId.has(serial+1)) serial++
    const {id=++serial,key,x=0,z=0,y=habitatAt(p),heading=random()*tau,hunger=0.19+0.38*random(),
      energy=0.67+0.33*random(),age=p.juvenile?0:1,home=null}=input
    const generatedSex=input.sex===undefined?(random()<0.5?'f':'m'):undefined
    const sex=input.sex===undefined?p.sex??generatedSex:input.sex
    unique(byId,id)
    if(!Number.isFinite(x+y+z+heading+hunger+energy+age)||age<0||hunger<0||hunger>1||energy<0||energy>1||
      !['f','m'].includes(sex)||x<minX||x>maxX||z<minZ||z>maxZ) throw new RangeError('Invalid wildlife actor')
    const phase=random()*tau
    const a={id,key,x,z,y,heading,hunger,energy,age,sex,home,leader:input.leader,
      leaderIndex:byId.get(input.leader)?.index,phase,stridePhase:phase/tau,index:ordinal++,
      vx:0,vy:0,vz:0,turnRate:0,gx:x,gz:z,gy:y,baseX:x,baseZ:z,baseY:y,returnX:x,returnZ:z,returnY:y,
      state:'idle',since:clock,until:clock,calmAt:0,readyAt:clock,breedAt:0,starving:0,unfit:0,
      target:null,patch:null,carry:null,captor:null,mate:null,alarm:null,attack:null,hop:null,brood:null,hidden:false,
      climb:null,climbTravel:0,climbYaw:0,climbSpeed:0,settling:null,launch:null,aloft:false,touch:null,print:null,release:null,
      senses:{prey:null,threat:null,same:null,mate:null,player:null},tier:'near',nextThink:clock,lastTick:steps,wake:true,
      moving:0,distance:0,wing:0,bank:0,pitch:0,alert:0,scale:1,rigScale:1,rigLength:1,grewFrom:null,active:true,reason:null,removed:false,checked:clock,consumeAt:0}
    if(input.leader!=null)inherit(a,byId.get(input.leader))
    grow(a,p)
    const activity=status(a)
    a.active=activity.active
    a.reason=activity.reason
    if(input.readyIn!=null) a.readyAt=clock+positive(input.readyIn,'foraging delay')
    if(input.restFor!=null) {
      positive(input.restFor,'rest duration')
      a.state='rest'
      a.until=clock+input.restFor
    }
    if(!a.active) {
      a.state=p.kind==='bird'||p.kind==='mammal'?'sleep':'shelter'
      a.hidden=a.state==='shelter'||p.escape==='burrow'||a.y>0.08&&a.home==null
    }
    history.set(a,{x,z,y,heading,distance:0,stridePhase:a.stridePhase,stamp:clock,span:0})
    if(a.leaderIndex!=null) ancestry.set(a,new Set([a.leaderIndex]))
    byId.set(id,a)
    actors.push(a)
    residents.set(key,(residents.get(key)??0)+1)
    if(event) {report(event,a);if(event==='arrive') stats.arrivals++}
    return a
  }
  for(const input of initial) {
    if(!spawn(input,null)) throw new RangeError('Initial population exceeds limit')
  }
  for(const order of options.herds??[])herding.herd(order)
  function releasePrey(a) {
    const b=byId.get(a.carry)
    a.carry=null
    if(!b)return
    b.captor=null
    b.hidden=false
    b.nextThink=clock
    b.wake=true
    b.hop=null;b.climb=null;b.launch=null;b.aloft=false;b.touch=b.print=b.release=b.recentHop=null
    b.x=safeX(b.x);b.z=safeZ(b.z)
    if(b.pickup&&walkable&&!walkable(b.x,b.z,b)) {
      b.x=b.pickup.x;b.z=b.pickup.z
    }
    b.y=habitatAt(rules[b.key])
    b.vx=b.vy=b.vz=b.moving=0
    stay(b)
    state(b,'idle')
    remember(b,0)
  }
  function remove(a,why='depart') {
    if(!a||a.removed) return false
    herding.remove(a)
    if(a.nursing)farm.stop(a)
    if(a.mate!=null) separate(a)
    // A host may reuse an ID on the next spawn. A committed leap should
    // finish as a miss, never transfer the strike to the new occupant.
    for(const hunter of actors) {
      if(hunter.target===a.id) {
        hunter.target=null
        if(!hunter.attack) hunter.nextThink=clock
      }
      if(hunter.leaderIndex===a.index) {hunter.leader=undefined;hunter.leaderIndex=undefined}
    }
    if(a.carry!=null) releasePrey(a)
    if(a.captor!=null) {
      const parent=byId.get(a.captor)
      if(parent) parent.carry=null
    }
    a.removed=true
    a.hidden=true
    byId.delete(a.id)
    residents.set(a.key,residents.get(a.key)-1)
    if(why!=='eaten') {stats.departures++;report(why,a)}
    return true
  }
  function compact() {
    let n=0
    for(const a of actors) if(!a.removed) actors[n++]=a
    actors.length=n
  }
  function nearest(a,kinds,purpose='rest',avoid=null) {
    if(!kinds.length) return null
    const p=rules[a.key]
    let best=null,score=Infinity
    land.visit(a,max(1.14,p.vision*1.52,p.dash*3), (s,r2)=>{
      const rank=kinds.indexOf(s.kind)
      if(rank<0||purpose==='food'&&s.amount<0.043) return
      // Nothing outside the bounds can be reached. Cover still reaches in.
      if(purpose!=='cover'&&(s.x!==safeX(s.x)||s.z!==safeZ(s.z))) return
      if(!p.air&&!p.climb&&s.y>0.13||walkable&&!walkable(s.x,s.z,a)&&s.y<0.016) return
      if(purpose==='nest'&&actors.some(b=>b.brood?.patch===s.id&&b!==a)) return
      const danger=avoid?max(0,p.alarm-distance(avoid,s)):0
      const cost=sqrt(r2)*(1+0.25*rank)+0.089*rank+danger*3.1-s.cover*0.153-
        (s.id===a.home?0.31:0)-(purpose==='food'?min(s.amount,1)*0.051:0)
      if(cost<score) {score=cost;best=s}
    })
    return best
  }
  function goTo(a,s) {
    a.patch=s.id
    const p=rules[a.key]
    if((s.kind==='tree'||s.kind==='cavity')&&birdGait(a.key,p)?.climb) {
      if(a.climb?.patch===s&&!a.climb.depart)return
      if((!a.climb||a.climb.stage==='approach')&&startTrunk(a,s))return
    }
    if(p.climb&&['tree','cavity','branch'].includes(s.kind)) {
      if(a.climb?.patch.id===s.id&&!a.climb.depart)return
      if((!a.climb||a.climb.stage==='approach')&&startClimb(a,s,p))return
      if(s.y>.08) {
        a.patch=null
        goal(a,s.x,s.z,0)
        return
      }
    }
    goal(a,s.x,s.z,rules[a.key].submerged?min(-0.031,s.y):s.y)
  }
  const climbContact=()=>({position:{x:0,y:0,z:0},normal:{x:0,y:0,z:0},tangent:{x:0,y:0,z:0}})
  const contact=climbContact(),bottom=climbContact()
  function hostContact(id,u,seconds,out) {
    const frame=climbAt?.(id,u,seconds,out)
    if(!frame)return false
    for(const key of ['position','normal','tangent']) {
      const {x,y,z}=frame[key]??{}
      if(!Number.isFinite(x+y+z))return false
      out[key].x=x;out[key].y=y;out[key].z=z
    }
    return hypot(out.normal.x,out.normal.y,out.normal.z)>.001&&hypot(out.tangent.x,out.tangent.y,out.tangent.z)>.001
  }
  function sampleClimb(route,u,seconds,out) {
    if(route.host&&hostContact(route.patch.id,u,seconds,out))return out
    // Keep an entry-to-exit segment even if a streamed host removes its
    // sampler while an animal is attached.
    const {position,normal,tangent}=out
    const {base,end}=route
    position.x=base.x+(end.x-base.x)*u
    position.y=base.y+(end.y-base.y)*u
    position.z=base.z+(end.z-base.z)*u
    normal.x=route.nx;normal.y=route.ny;normal.z=route.nz
    tangent.x=end.x-base.x;tangent.y=end.y-base.y;tangent.z=end.z-base.z
    return out
  }
  function startClimb(a,s,p) {
    const host=hostContact(s.id,0,clock,bottom)&&hostContact(s.id,1,clock,contact)
    if(!host&&s.y<=.08)return false
    const base=host?{...bottom.position}:{x:s.x,y:0,z:s.z}
    const end=host?{...contact.position}:{x:s.x,y:s.y,z:s.z}
    const length=hypot(end.x-base.x,end.y-base.y,end.z-base.z)
    if(length<.08)return false
    const dx=host?bottom.normal.x:a.x-base.x,dz=host?bottom.normal.z:a.z-base.z
    const d=hypot(dx,dz),nx=d>.001?dx/d:-cos(a.heading),nz=d>.001?dz/d:-sin(a.heading)
    const lead=clamp(p.reach*2.35,.14,.29)
    const x=base.x+nx*lead,z=base.z+nz*lead
    if(x!==safeX(x)||z!==safeZ(z)||walkable&&!walkable(x,z,a))return false
    a.climb={patch:s,host,base,end,length,lead,nx,nz,ny:host?bottom.normal.y:0,stage:'approach',depart:false}
    a.climbTravel=-lead;a.climbYaw=0
    goal(a,x,z,0,true)
    return true
  }
  // A woodpecker or nuthatch flies to the lower trunk and hitches upward.
  // It leaves on the wing, so the route has no lead-in or descent.
  function startTrunk(a,s) {
    const host=hostContact(s.id,0,clock,bottom)&&hostContact(s.id,1,clock,contact)
    const base=host?{...bottom.position}:{x:s.x,y:0,z:s.z}
    const end=host?{...contact.position}:{x:s.x,y:s.y,z:s.z}
    const length=hypot(end.x-base.x,end.y-base.y,end.z-base.z)
    if(length<.31)return false
    const dx=host?bottom.normal.x:a.x-base.x,dz=host?bottom.normal.z:a.z-base.z
    const d=hypot(dx,dz),nx=d>.001?dx/d:-cos(a.heading),nz=d>.001?dz/d:-sin(a.heading)
    const travel=clamp(length*.31,.14,.47)
    a.climb={patch:s,host,base,end,length,lead:0,nx,nz,ny:host?bottom.normal.y:0,stage:'approach',depart:false,trunk:true,
      attached:Infinity,hitch:null,last:null}
    a.climbTravel=travel;a.climbYaw=0
    sampleClimb(a.climb,travel/length,clock,contact)
    goal(a,contact.position.x,contact.position.z,contact.position.y,true)
    return true
  }
  function trunkMotion(a,p,route) {
    const gait=birdGait(a.key,p),{length}=route
    if(places.get(route.patch.id)!==route.patch) {
      if(route.stage==='approach'){a.climb=null;return false}
      route.depart=true
    }else if(!route.host) {
      route.base.x=route.end.x=route.patch.x
      route.base.z=route.end.z=route.patch.z
      route.end.y=route.patch.y
    }
    if(route.stage==='approach') {
      sampleClimb(route,a.climbTravel/length,clock,contact)
      const {x,y,z}=contact.position
      goal(a,x,z,y,true)
      if(distanceToGoal(a)>.012||Math.abs(a.y-y)>.012)return false
      route.stage='ascent'
      route.attached=clock
      a.hop=a.launch=null;a.aloft=false
      a.heading=wrap(atan2(-route.nz,-route.nx))
    }
    const hitch=route.hitch
    if(hitch&&clock>=hitch.at+hitch.duration) {
      a.climbTravel=hitch.from+hitch.distance
      route.last=hitch;route.hitch=null
    }
    if(!route.hitch&&!route.depart&&route.stage==='ascent') {
      const left=length-a.climbTravel
      if(left<.001)route.stage='perch'
      else {
        const distance=left/Math.ceil(left/gait.hitch-.001)
        const pause=route.last?gait.hitchTime*(.61+.52*sin(clock*2.7+a.phase)**2):.23
        route.hitch={at:(route.last?route.last.at+route.last.duration:clock)+pause,from:a.climbTravel,distance,
          duration:gait.hitchTime*sqrt(distance/gait.hitch)}
        if(route.hitch.at<clock)route.hitch.at=clock
      }
    }
    if(route.depart&&(!route.hitch||clock<=route.hitch.at)) {
      // Push off with both feet, turn away from the bark and open the wings.
      a.release={route,travel:a.climbTravel}
      a.climb=null
      a.heading=wrap(atan2(route.nz,route.nx))
      a.launch={at:clock+gait.brace,speed:p.dash*.63,drift:p.dash*.35,off:false}
      a.moving=0
      return true
    }
    let u=a.climbTravel
    if(route.hitch)u+=route.hitch.distance*hitchRise((clock-route.hitch.at)/route.hitch.duration)
    sampleClimb(route,clamp(u/length),clock,contact)
    a.x=safeX(contact.position.x);a.z=safeZ(contact.position.z);a.y=contact.position.y
    a.moving=0
    a.wing=clamp(a.wing-.16)
    if(!route.depart)goal(a,a.x,a.z,a.y,true)
    return true
  }
  function climbMotion(a,p,dt) {
    a.climbSpeed=0
    const route=a.climb
    if(!route)return false
    if(route.trunk)return trunkMotion(a,p,route)
    const {length,lead}=route
    const patch=places.get(route.patch.id)
    if(patch!==route.patch) {
      if(route.stage==='approach'){a.climb=null;return false}
      route.depart=true
      a.hidden=false
    }else if(route.host){
      if(hostContact(patch.id,0,clock,bottom)) {
        Object.assign(route.base,bottom.position)
        const n=hypot(bottom.normal.x,bottom.normal.z)
        if(n>.001) {
          route.nx=bottom.normal.x/n
          route.nz=bottom.normal.z/n
          route.ny=bottom.normal.y/n
        }
      }
      if(hostContact(patch.id,1,clock,contact))Object.assign(route.end,contact.position)
    }else{
      route.base.x=route.end.x=patch.x
      route.base.z=route.end.z=patch.z
      route.end.y=patch.y
    }
    const {nx,nz}=route
    if(route.stage==='approach') {
      sampleClimb(route,0,clock,bottom)
      goal(a,bottom.position.x+nx*lead,bottom.position.z+nz*lead,0,true)
      if(distanceToGoal(a)>.026)return false
      if(Math.abs(wrap(a.heading-atan2(-nz,-nx)))>.22) {
        a.heading=wrap(a.heading+clamp(wrap(atan2(-nz,-nx)-a.heading),-9*dt,9*dt))
        return true
      }
      route.stage='ascent'
    }
    if(route.depart&&route.stage!=='turn'&&route.stage!=='descent'){
      route.pivot=a.climbTravel
      route.turnTime=0
      route.stage='turn'
    }
    const before=a.climbTravel
    if(route.stage==='ascent') {
      const speed=min(p.dash*.61,.48+1.5*max(0,length-a.climbTravel))
      a.climbTravel=min(length,a.climbTravel+speed*dt)
      if(a.climbTravel===length)route.stage='perch'
    }else if(route.stage==='turn') {
      // Brace for the pivot and load the forefeet again before descent.
      // Start and finish with zero angular velocity.
      route.turnTime+=dt
      const u=clamp(route.turnTime/.48)
      a.climbYaw=Math.PI*u*u*(3-2*u)
      if(u===1)route.stage='descent'
    }else if(route.stage==='descent') {
      const speed=min(p.dash*.52,.31+1.9*max(0,a.climbTravel+lead))
      a.climbTravel=max(-lead,a.climbTravel-speed*dt)
    }
    const u=a.climbTravel
    a.climbSpeed=(u-before)/dt
    sampleClimb(route,clamp(u/length),clock,contact)
    a.x=safeX(contact.position.x-nx*min(0,u))
    a.z=safeZ(contact.position.z-nz*min(0,u))
    a.y=u<0?0:contact.position.y
    a.heading=wrap(atan2(-nz,-nx)+a.climbYaw)
    if(!route.depart)goal(a,a.x,a.z,a.y,true)
    if(route.stage==='descent'&&u===-lead) {
      a.climb=null
      a.moving=min(a.moving,p.speed)
      if(a.state==='return')a.until=max(a.until,clock+4.5)
    }
    return true
  }
  function visible(a,b,r2,p) {
    if(r2>p.vision**2||a===b||bodyCover(b)||b.removed) return false
    const face=(b.x-a.x)*cos(a.heading)+(b.z-a.z)*sin(a.heading)
    // Sight is directional. Movement is audible at close range.
    if(r2>p.vision**2*0.12&&face< -0.41*sqrt(r2)&&hypot(b.vx,b.vz)<0.51) return false
    return !canSee||canSee(a,b,clock)
  }
  function groupRelated(a,b) {
    const p=rules[a.key],q=rules[b.key]
    if(a.leaderIndex===b.index||b.leaderIndex===a.index)return true
    if(p.family&&(p.family===(q.family??b.key)||q.family===a.key)||
      q.family&&(q.family===(p.family??a.key)||p.family===b.key)) return true
    // Same-model pairs have always been eligible for mating. Social strength
    // only controls whether they later follow one another while wandering.
    if(a.key===b.key) return true
    return p.mother===b.key||p.adultMale===b.key||p.adultFemale===b.key||
      q.mother===a.key||q.adultMale===a.key||q.adultFemale===a.key
  }
  function relatedByParent(a,b) {
    if(a.leaderIndex===b.index||b.leaderIndex===a.index)return true
    const x=ancestry.get(a),y=ancestry.get(b)
    if(x?.has(b.index)||y?.has(a.index))return true
    if(x&&y)for(const id of x)if(y.has(id))return true
    return false
  }
  function mateCompatible(a,b,p,q) {
    if(a.sex===b.sex||relatedByParent(a,b)||p.sex&&a.sex!==p.sex||q.sex&&b.sex!==q.sex)return false
    return p.family||q.family?!!p.family&&p.family===q.family:a.key===b.key
  }
  function personalGap(a,b,p=rules[a.key],q=rules[b.key]) {
    // Side by side needs less room than nose to tail. Project a pair
    // of body ellipses onto their line of centres for the avoidance pass.
    const u=(p.clearance??0)*a.rigLength,v=(q.clearance??0)*b.rigLength
    if(!u&&!v)return .045
    const dx=b.x-a.x,dz=b.z-a.z,scale=1/max(.0001,hypot(dx,dz))
    const fa=(dx*cos(a.heading)+dz*sin(a.heading))*scale
    const fb=(dx*cos(b.heading)+dz*sin(b.heading))*scale
    return max(.045,u*sqrt(.229+.771*fa*fa)+v*sqrt(.229+.771*fb*fb))
  }
  function personalSpace(a,p) {
    if(!p.social||!p.clearance||pursuits.has(a.state)||a.state==='drive'||a.nursing||
      ['flee','flush','leave','carry','recover','return','court','nest','burrow'].includes(a.state)) return {x:0,z:0}
    const radius=max(.07,p.clearance*max(.54,a.rigLength)*2.49,p.juvenile?1.26:0)
    let x=0,z=0
    grid.visit(a,radius,(b,r2)=>{
      if(b===a||!b.active||b.removed||bodyCover(b)||!groupRelated(a,b))return
      const gap=personalGap(a,b,p,rules[b.key]),d=sqrt(r2)
      if(d>=gap*1.22)return
      const pressure=clamp((gap*1.22-d)/(gap*1.22))**1.25
      const inv=d>1e-5?1/d:1/max(.0001,hypot(cos(a.phase)-cos(b.phase),sin(a.phase)-sin(b.phase)))
      x+=(d>1e-5?(a.x-b.x)*inv:cos(a.phase-b.phase))*pressure
      z+=(d>1e-5?(a.z-b.z)*inv:sin(a.phase-b.phase))*pressure
    })
    const strength=hypot(x,z)
    if(strength>1) {x/=strength;z/=strength}
    return {x,z}
  }
  // Horizontal discs approximate the pelvis, rib cage and head. A
  // single sphere either lets a foal run under the mare or keeps two
  // side-by-side walkers implausibly far apart. Only nearby ground animals
  // with a declared clearance participate. No mesh or pair table is needed.
  const horseBody=[-.72,.52,0,.54,.67,.54,1.56,.37]
  const hoofBody=[-.719,.571,0,.57,.707,.562,1.53,.462]
  const pigBody=[-.88,.618,0,.602,.842,.61,1.723,.503]
  const cattleBody=[-.74,.628,0,.6,.698,.61,1.495,.568]
  const birdBody=[-.61,.603,.263,.633,.848,.433]
  const youngCat=[-1.312,.295,-.738,.49,-.13,.478,.511,.478,1.162,.45]
  const smallBody=[-1.563,.326,-.973,.331,-.55,.434,.071,.423,.498,.43,.937,.378]
  function hull(p) {
    if(p.kind==='bird')return birdBody
    if(p.family==='horse')return horseBody
    if(p.family==='bull')return cattleBody
    if(p.family==='wild-boar'||p.family==='pig')return pigBody
    if(p.family?.endsWith('cat'))return p.juvenile?youngCat:smallBody
    return p.attack==='pounce'?smallBody:hoofBody
  }
  function roomFor(a,b,q) {
    if(a.nursing!=null&&a.nursing===b.nursing)return false
    return q.clearance&&!b.removed&&!bodyCover(b)&&b.y<=.055&&a.mate!==b.id&&
      (rules[a.key].juvenile||q.juvenile||groupRelated(a,b))&&a.target!==b.id&&b.target!==a.id
  }
  // Choose a tangent before reaching a moving neighbour. Retain the side
  // until clear, otherwise two animals can dodge into each other repeatedly.
  function avoid(a,p,dx,dz,d,speed) {
    const u=p.clearance*a.rigLength
    if(d<u*.23||pursuits.has(a.state)||a.state==='court')return 0
    const c=dx/d,s=dz/d,look=min(d,speed*.587+u*1.54)
    let nearest=Infinity,chosen=null,angle=0
    grid.visit(a,look+2.03,(b,d2)=>{
      const q=rules[b.key]
      if(!roomFor(a,b,q))return
      const v=q.clearance*b.rigLength
      if(d2>(look+2.08*v)**2)return
      const hullB=hull(q),h=cos(b.heading),k=sin(b.heading)
      const ahead=(b.x-a.x)*c+(b.z-a.z)*s
      const horizon=clamp((ahead-u-v)/max(.01,speed),0,.365)
      const x=b.x-a.x+b.vx*horizon,z=b.z-a.z+b.vz*horizon
      const along=x*c+z*s,across=z*c-x*s
      let left=0,right=0,risk=Infinity
      for(let j=0;j<hullB.length;j+=2){
        const off=hullB[j]*v,forward=along+off*(h*c+k*s)
        const side=across+off*(k*c-h*s),width=.59*u+v*hullB[j+1]
        if(forward<.1*u||forward>look+width||Math.abs(side)>width*1.38)continue
        const reach=max(.21*u,forward-.79*u)
        left=max(left,atan2(width*1.23-side,reach))
        right=max(right,atan2(width*1.23+side,reach))
        if(Math.abs(side)<width*1.08)risk=min(risk,forward-width)
      }
      if(risk>=nearest)return
      nearest=risk
      const sign=a.neighbour===b.index?a.passSide:left<right?-1:1
      angle=clamp(sign<0?-left:right,-1.34,1.34)
      chosen=b.index
    })
    a.neighbour=chosen
    if(chosen!=null)a.passSide=Math.sign(angle)
    return angle
  }
  function separateBodies(a,p,dt) {
    if(!p.clearance||a.y>.055||a.captor!=null||pursuits.has(a.state)||a.state==='leave')return
    const aa=hull(p),u=a.rigLength*p.clearance,c=cos(a.heading),s=sin(a.heading)
    const radius=2*u+2.1
    let x=a.x,z=a.z
    grid.visit(a,radius,(b,d2)=>{
      const q=rules[b.key]
      if(!roomFor(a,b,q))return
      const v=q.clearance*b.rigLength
      if(d2>5.04*(u+v)**2)return
      const bb=hull(q),h=cos(b.heading),k=sin(b.heading)
      // Resolve the deepest contact first. A limited correction also
      // handles deliberately crowded initial positions without teleporting.
      let depth=0,nx=0,nz=0
      for(let i=0;i<aa.length;i+=2)for(let j=0;j<bb.length;j+=2) {
        const dx=x+c*u*aa[i]-b.x-h*v*bb[j],dz=z+s*u*aa[i]-b.z-k*v*bb[j]
        const gap=(u*aa[i+1]+v*bb[j+1])*(i===aa.length-2&&j===bb.length-2?.92:1)
        const r2=dx*dx+dz*dz
        if(r2>=gap*gap)continue
        const d=sqrt(r2)
        if(gap-d<=depth)continue
        depth=gap-d
        nx=d>.00001?dx/d:cos(a.phase)
        nz=d>.00001?dz/d:sin(a.phase)
      }
      if(!depth)return
      const push=min(depth,dt*max(p.speed*a.rigLength*1.6,a.moving*1.1))
      x=safeX(x+nx*push)
      z=safeZ(z+nz*push)
    })
    if((a.x!==x||a.z!==z)&&(!walkable||walkable(x,z,a))) {
      a.x=x;a.z=z
    }
  }
  function leaderFor(a,p) {
    if(!p.juvenile||a.age>=1)return null
    if(a.leader!=null) {
      const current=byId.get(a.leader)
      if(current&&current.age>=1&&!current.removed&&(a.leaderIndex==null||a.leaderIndex===current.index)&&groupRelated(a,current)) {
        a.leaderIndex=current.index
        inherit(a,current)
        return current
      }
      if(current&&a.leaderIndex!==current.index) {a.leader=undefined;a.leaderIndex=undefined}
    }
    const radius=max(.35,min(p.vision,max(p.social??0,p.clearance??0,.35)*1.7))
    let female=null,male=null,femaleD=Infinity,maleD=Infinity
    grid.visit(a,radius,(b,d2)=>{
      if(!b.active||b.removed||b.captor!=null||b.age<1||bodyCover(b)||b.state==='leave')return
      const q=rules[b.key]
      if(!groupRelated(a,b))return
      // A calf can keep up with a Simmental cow even though its default
      // adult model is Holstein. Never pick an unrelated nearby herd.
      const variant=!q.juvenile&&q.young===a.key&&p.family&&q.family===p.family
      if((p.mother===b.key||p.adultFemale===b.key||variant)&&b.sex==='f'&&d2<femaleD) {female=b;femaleD=d2}
      if((p.adultMale===b.key||variant)&&b.sex==='m'&&d2<maleD) {male=b;maleD=d2}
    })
    const parent=female??male
    if(!parent)return null
    inherit(a,parent)
    a.leader=parent.id
    a.leaderIndex=parent.index
    const ids=ancestry.get(a)??new Set()
    ids.add(parent.index)
    ancestry.set(a,ids)
    return parent
  }
  function follow(a,b,p) {
    const adult=rules[b.key],c=cos(b.heading),s=sin(b.heading)
    if(p.water&&p.kind==='bird'){
      // Follow the preceding swimmer's wake. A turn propagates from
      // the front of the line, without pivoting the brood as one unit.
      let front=b
      grid.visit(a,p.vision,(other)=>{
        if(other.key===a.key&&other.leaderIndex===b.index&&other.index<a.index&&
          !other.removed&&!bodyCover(other)&&(front===b||other.index>front.index))front=other
      })
      const gap=(rules[front.key].clearance*front.rigLength+p.clearance*a.rigLength)*1.48
      const lag=distance(a,front),f=front.heading,side=.14*gap*sin(a.phase+clock*1.14)
      const pace=front.moving>.046
      if(lag<gap*(pace?.89:1.04))stay(a)
      else goal(a,front.x-gap*.78*cos(f)-side*sin(f),front.z-gap*.78*sin(f)+side*cos(f),front.y)
      a.patch=null
      a.trailSpeed=clamp(front.moving+(lag-gap)*1.76,p.speed*.61,p.dash*1.13)
      state(a,'group',.38)
      return true
    }
    const gap=max(.064,(p.clearance??.042)*a.rigLength+(adult.clearance??.057)*b.rigLength)
    // Stay on the near flank. Catching up alongside the mother is safer
    // than trying to reach a point underneath her when she turns around.
    const lateral=(a.z-b.z)*c-(a.x-b.x)*s
    if(!a.flank||lateral*a.flank<-.64*gap)a.flank=Math.sign(lateral)||(a.index%2?1:-1)
    const side=a.flank*gap*(.898+.119*sin(a.phase))
    const lead=.155
    const lag=gap*(.88+.261*cos(a.phase))
    const x=b.x+b.vx*lead-c*lag-s*side
    const z=b.z+b.vz*lead-s*lag+c*side
    if(hypot(a.x-x,a.z-z)<.227*gap&&b.moving<adult.speed*.28)stay(a)
    else goal(a,x,z,b.y)
    a.patch=null
    a.trailSpeed=undefined
    state(a,'group',.71)
    return true
  }
  // Hunters that strike from their feet drop to the ground to do it. Prey
  // resting above their reach would hold them underneath for good.
  function strikeable(a,b,p) {
    if(p.attack==='dive'||p.attack==='snatch'||a.key==='otter'&&rules[b.key].submerged) return true
    const reach=p.attack==='tongue'?0.154:0.074
    return b.y<reach||Math.abs(a.y-b.y)<reach
  }
  function perceive(a,p) {
    const s=a.senses
    s.prey=s.threat=s.same=s.mate=s.player=null
    let best=Infinity,danger=Infinity,kin=Infinity,pair=Infinity
    const scan=max(p.vision,p.alarm)
    for(const player of players) {
      const r2=d2(a,player),range=p.alarm*(player.noise??1)+max(0,player.radius??0)
      if(r2<=range*range&&r2<danger&&Math.abs(a.y-(player.y??0))<max(1.8,p.vision)&&
        (!canSee||r2<range*range*0.16||canSee(a,player,clock))) {s.player=player;danger=r2}
    }
    grid.visit(a,scan,(b,r2)=>{
      stats.neighbors++
      if(bodyCover(b)||b.removed) return
      const other=rules[b.key],dist=r2+(a.y-b.y)**2
      if(other.prey.includes(a.key)&&b.hunger>0.286&&b.readyAt<=clock&&!safeStates.has(b.state)&&
          other.attack&&b.carry==null) {
        const stealth=b.state==='dive'||b.state==='stalk'||other.attack==='pounce'&&
          (b.state==='pursue'||b.state==='pounce'&&clock-b.since<0.204)?other.stealth??1:
          other.attack==='tongue'?0.49:1
        const reach=p.alarm*(other.attack==='pounce'?1.07:0.76)*stealth
        if(dist<reach*reach&&dist<danger&&(!canSee||canSee(a,b,clock))) {s.threat=b.id;danger=dist}
      }
      if(!visible(a,b,dist,p)) return
      if(groupRelated(a,b)) {
        if(dist<kin) {s.same=b.id;kin=dist}
        if(dist<pair&&mateCompatible(a,b,p,other)&&readyToBreed(b,other)) {s.mate=b.id;pair=dist}
      }
      if(a.hunger>=0.35&&a.carry==null&&a.readyAt<=clock&&p.prey.includes(b.key)&&b.active&&
        (!safeStates.has(b.state)||b.state==='sleep')&&b.state!=='leave') {
        if(!p.air&&b.y>max(0.13,p.reach*1.38)&&!p.climb) return
        if(!strikeable(a,b,p)) return
        if(b.y< -0.01&&!p.water&&!p.submerged&&!(p.attack==='dive'||p.prey.includes('roach'))) return
        const priority=dist*(1+p.prey.indexOf(b.key)*0.032)*(a.target===b.id?0.38:1)
        if(priority<best) {s.prey=b.id;best=priority}
      }
    })
    return s
  }

  function readyToBreed(a,p) {
    const m=monthOf(weather)
    return a.active&&a.age>=1&&!p.juvenile&&(!p.sex||a.sex===p.sex)&&
      !(p.family&&a.sex==='f'&&!p.young)&&a.hunger<0.44&&a.energy>0.42&&clock>=a.breedAt&&
      a.carry==null&&a.mate==null&&!a.brood&&!a.attack&&!bodyCover(a)&&
      inBreedWindow(m,p.breedFrom,p.breedTo)&&a.calmAt<=clock&&actors.length<limit
  }
  function breed(a,b,p) {
    if(!b||a.sex!=='f'||!mateCompatible(a,b,p,rules[b.key])||p.family&&!p.young||
      !readyToBreed(a,p)||!readyToBreed(b,rules[b.key])) return false
    const nest=nearest(a,p.nursery,'nest')
    if(!nest||nest.cover<0.17) return false
    a.mate=b.id
    b.mate=a.id
    a.home=b.home=nest.id
    const angle=atan2(a.z-b.z,a.x-b.x)
    const spacing=p.submerged?.085:max(clamp(p.reach*1.12,.021,.098),p.clearance??0,rules[b.key].clearance??0)
    for(const adult of [a,b]) {
      adult.target=null
      goTo(adult,nest)
      const sign=a===adult?1:-1
      // A climber keeps its route up to the nest.
      if(!adult.climb) goal(adult,nest.x+cos(angle)*sign*spacing,nest.z+sin(angle)*sign*spacing,adult.gy)
      state(adult,'court',12)
      adult.wake=true
    }
    report('pair',a,b,{patch:nest.id})
    return true
  }
  function separate(a) {
    const mate=byId.get(a.mate)
    if(mate&&mate.mate===a.id) {mate.mate=null;mate.readyAt=clock+0.9;mate.nextThink=clock}
    a.mate=null
  }
  function atNest(a,nest) {
    if(a.climb)return a.climb.patch===nest&&a.climb.stage==='perch'
    return distanceToGoal(a)<.112&&Math.abs(a.y-nest.y)<0.195
  }
  function tend(a) {
    const b=byId.get(a.mate),nest=places.get(a.patch)
    if(!b||!nest||clock>a.until||!b.active||a.hunger>0.72) {separate(a);return false}
    if(a.sex==='f'&&atNest(a,nest)&&atNest(b,nest)) {
      a.brood={patch:nest.id,mate:b.id,mateIndex:b.index,left:24}
      a.breedAt=b.breedAt=clock+max(8,110/max(0.01,needRate))
      separate(a)
      stay(a);stay(b)
      state(a,'nest',3.3)
      state(b,'rest',1.8)
      report('nest',a,b,{patch:nest.id})
    }
    return true
  }
  function mature(a,p) {
    if(!p.juvenile||a.age<1)return p
    const key=a.adultKey??(a.sex==='m'?p.adultMale:p.adultFemale)
    if(!key||key===a.key||!Object.hasOwn(rules,key))return p
    const previous=a.key
    residents.set(previous,max(0,(residents.get(previous)??1)-1))
    residents.set(key,(residents.get(key)??0)+1)
    if(a.nursing)farm.stop(a)
    a.trailSpeed=undefined
    a.key=key
    a.grewFrom=previous
    a.wake=true
    a.nextThink=clock
    report('mature',a,null,{other:previous})
    return rules[key]
  }
  function metabolism(a,p,dt) {
    const life=dt*needRate
    if(p.juvenile&&a.age<1)leaderFor(a,p)
    if(a.brood) {
      const nest=places.get(a.brood.patch)
      a.brood.left-=life
      if(!nest||!a.active&&a.reason==='Out of season') a.brood=null
      else if(a.brood.left<=0&&actors.length<limit) {
        const key=p.young??(p.family?null:a.key),mateIndex=a.brood.mateIndex
        const child=key&&spawn({key,x:safeX(nest.x+0.041*cos(a.phase)),z:safeZ(nest.z+0.041*sin(a.phase)),
          y:p.submerged?min(-.04,nest.y):nest.y,age:0,hunger:0.21,energy:0.68,home:nest.id,leader:a.id},null)
        if(child) {
          ancestry.set(child,new Set([a.index,mateIndex].filter(Number.isInteger)))
          stats.births++
          report('birth',a,child,{patch:nest.id})
        }
        a.brood=null
      }
    }
    a.age+=life/156
    p=mature(a,p)
    if(p.juvenile||a.grewFrom||a.age<1||a.scale<1)grow(a,p)
    const resting=a.state==='sleep'||a.state==='rest'||a.state==='bask'||a.hidden
    const exertion=clamp(a.moving/p.dash)
    a.energy=clamp(a.energy+life*(resting?0.035:-0.00176-0.0077*exertion))
    a.hunger=clamp(a.hunger+life*(resting?0.0015:0.0038+0.0032*exertion))
    if(a.state==='suckle')farm.feed(a,dt,clock)
    a.starving=a.hunger>=1?a.starving+life:0
    if(a.starving>118) remove(a,'starve')
    return p
  }
  // Fish dart down and fan out independently. Sharing the same reed
  // socket would collapse the entire school onto one invisible point.
  function scatter(a,p,threat) {
    const away=d2(threat,a)<.00001?a.phase:atan2(a.z-threat.z,a.x-threat.x)
    const reach=p.dash*(.655+.17*sin(a.phase*3))
    let best=-Infinity
    for(let i=-2;i<=2;i++) {
      const yaw=away+.68*sin(a.phase)+i*.651
      const x=safeX(a.x+reach*cos(yaw)),z=safeZ(a.z+reach*sin(yaw))
      if(walkable&&!walkable(x,z,a))continue
      const room=hypot(x-a.x,z-a.z),clearance=hypot(x-threat.x,z-threat.z)
      const score=clearance+.71*room-.116*reach*Math.abs(i)
      if(score>best) {
        goal(a,x,z,max(-.254,min(a.y-.035,-.198-.037*sin(a.phase))))
        best=score
      }
    }
    if(best===-Infinity)stay(a)
    a.patch=null
    state(a,'flee',1.31)
  }
  function retreat(a,p,threat,propagate=true) {
    if(a.nursing)farm.stop(a)
    if(a.mate!=null) separate(a)
    const fresh=a.calmAt<=clock||a.state==='return'
    if(fresh) {
      a.returnX=a.x;a.returnZ=a.z;a.returnY=a.y
      report('alarm',a,threat.key?threat:null,{source:threat.key?'predator':'observer'})
    }
    a.alarm=threat.id??'observer'
    a.alert=1
    if(p.escape==='withdraw'&&a.state!=='withdraw')a.previousCalmAt=a.calmAt
    a.calmAt=clock+2.32+0.81*(sin(a.phase)+1)
    a.target=null;a.attack=null
    if(fresh&&propagate&&(p.family||p.social)) {
      const radius=max(p.alarm*.6,min(p.social??p.alarm,3.8))
      grid.visit(a,radius,(b,r2)=>{
        if(b===a||r2>radius*radius||!b.active||b.removed||b.captor!=null||bodyCover(b)||!groupRelated(a,b))return
        if(b.alarm===(threat.id??'observer')&&b.calmAt>clock)return
        retreat(b,rules[b.key],threat,false)
      })
    }
    if(a.hidden||a.state==='withdraw'||a.state==='freeze'||a.state==='burrow') return
    if(p.escape==='withdraw'||p.escape==='freeze') {state(a,p.escape);stay(a);return}
    const flush=p.escape==='flush'
    if(a.state==='flee'||a.state==='flush') {
      if(d2(a,threat)>0.025||clock-a.since<0.74) return
    }
    if(p.submerged) {
      if(a.state!=='watch'||fresh||d2(a,threat)<.029) scatter(a,p,threat)
      return
    }
    let place=nearest(a,p.refuge,'hide',threat)
    if(place&&distance(place,threat)<p.alarm*0.44&&p.escape!=='burrow'&&place.cover<0.67) place=null
    if(p.escape==='burrow') {
      stay(a)
      a.patch=place?.id??null
      state(a,'burrow',a.key==='earthworm'?0.55:0.29)
      return
    }
    if(place) {
      goTo(a,place)
      const parent=p.juvenile&&byId.get(a.leader)
      if(parent&&p.clearance&&!flush) {
        // Siblings fan out on approach to the same patch of cover.
        const yaw=atan2(place.z-parent.z,place.x-parent.x)
        const lateral=(a.z-parent.z)*cos(yaw)-(a.x-parent.x)*sin(yaw)
        const flank=Math.sign(lateral)||a.flank||(a.index%2?1:-1)
        const gap=p.clearance*a.rigLength+(rules[parent.key].clearance??.1)*parent.rigLength
        const side=gap*flank*(.793+.147*sin(a.phase))
        const lag=gap*(.635+.252*cos(a.phase))
        goal(a,place.x-cos(yaw)*lag-sin(yaw)*side,place.z-sin(yaw)*lag+cos(yaw)*side,a.gy)
      }
    } else {
      const away=d2(threat,a)<0.00001?a.phase:atan2(a.z-threat.z,a.x-threat.x)
      const reach=max(p.alarm*1.72,p.dash*0.98)
      goal(a,a.x+reach*cos(away),a.z+reach*sin(away),flush?p.air:p.submerged?-0.22:0)
      a.patch=null
    }
    if(flush&&a.gy<0.12) a.gy=p.air
    state(a,flush?'flush':'flee',1.84)
  }
  function recover(a,p) {
    if(a.state==='burrow'&&clock>=a.until) {state(a,'hidden');a.hidden=true}
    const climb=a.climb
    if((a.state==='flee'||climb?.trunk&&a.state==='flush')&&climb&&!climb.depart) {
      if(climb.stage!=='perch')return true
      a.hidden=climb.patch.cover>0.38
      state(a,a.hidden?'hidden':'watch')
    }else if((a.state==='flee'||a.state==='flush')&&
      (distanceToGoal(a)<max(0.022,p.reach*0.37,(p.clearance??0)*a.rigLength*.68)&&Math.abs(a.y-a.gy)<0.07||clock>a.until)) {
      if(a.state==='flush') {
        state(a,'watch')
        if(!a.aloft||a.patch==null)stay(a)
        // Without a perch at the end of its escape, a small bird lands.
        if(a.patch==null&&a.aloft)a.gy=0
      }
      else {
        const place=places.get(a.patch)
        a.hidden=!!place&&distance(a,place)<place.radius+0.064&&place.cover>0.38
        state(a,a.hidden?'hidden':'watch')
        stay(a)
      }
    }
    if(a.calmAt>clock) return true
    if(a.alarm!=null) {
      a.alarm=null
      a.hidden=false
      a.patch=null
      goal(a,a.returnX,a.returnZ,a.returnY)
      state(a,'return',4.5)
      report('return',a)
    }
    if(a.state==='return'&&(a.climb?.depart||clock<a.until&&(distanceToGoal(a)>0.051||Math.abs(a.y-a.gy)>0.05))) return true
    return false
  }

  function attention(a,p,conditions) {
    const wasActive=a.active
    const entry=status(a,conditions)
    a.active=entry.active
    a.reason=entry.reason
    if(!a.active) {
      if(a.mate!=null) separate(a)
      if(a.nursing)farm.stop(a)
      a.target=null;a.attack=null;a.alarm=null
      if(entry.reason==='Out of season'||entry.reason==='Different biome') {
        a.unfit+=max(tick,clock-a.checked)
        if(a.unfit>8) {depart(a);return false}
      }
      const refuge=places.get(a.home)??nearest(a,p.refuge)
      if(refuge) goTo(a,refuge)
      else if(airborne(p)) goal(a,a.x,a.z,0)
      else stay(a)
      const sleep=p.kind==='bird'||p.kind==='mammal'
      const home=(!a.climb||a.climb.stage==='perch')&&distanceToGoal(a)<0.069+crowding(a,p)&&Math.abs(a.gy-a.y)<0.024
      a.hidden=home&&(!sleep||p.escape==='burrow'||refuge?.kind==='burrow'||refuge?.kind==='cavity'||p.aloft&&!refuge)
      state(a,home?sleep?'sleep':'shelter':'retire')
      return false
    }
    a.unfit=0
    if(!wasActive||a.state==='shelter'||a.state==='retire') {
      // A settled animal still has to get its feet beneath it at
      // daybreak. Preserve the start of sleep for the pose sampler.
      const clip=sleepCycle(a.key,p.family)
      if(!wasActive&&a.state==='sleep'&&clip){
        const tempo=restTempo(clip,p.juvenile)
        const settling=max(0,clip.downTime*tempo+.51-(clock-a.since))
        a.hidden=false
        stay(a)
        a.until=clock+settling+clip.upTime*tempo
        report('emerge',a)
        return true
      }
      a.hidden=false
      state(a,'idle')
      report('emerge',a)
    }
    return true
  }
  function depart(a) {
    if(a.state==='leave') return
    a.hidden=false;a.target=null;a.patch=null
    const ds=[a.x-minX,maxX-a.x,a.z-minZ,maxZ-a.z]
    const edge=ds.indexOf(min(...ds))
    const p=rules[a.key]
    goal(a,edge===0?minX:edge===1?maxX:a.x,edge===2?minZ:edge===3?maxZ:a.z,p.submerged?a.y:p.air??0)
    state(a,'leave',6)
  }
  function distanceToGoal(a){return hypot(a.gx-a.x,a.gz-a.z)}
  function forage(a,p) {
    const patch=nearest(a,p.food,'food')
    if(!patch) return false
    goTo(a,patch)
    const flower=patch.kind==='flower'
    // A cow stops with its muzzle at the patch. Driving both body
    // centres to one point traps a pair nose to nose before either eats.
    const crops=!flower&&p.clearance&&p.kind==='mammal'
    // Hens crowd round one spot too. Each eats from its own side.
    const pecks=!flower&&p.clearance&&p.kind==='bird'&&!p.submerged&&patch.y<.05&&a.y<.05
    const reach=crops?max(p.clearance,p.reach*.954)*a.rigLength:pecks?1.42*p.clearance*a.rigLength:0
    const radius=flower?.008:max(.02,min(.13,patch.radius),reach)
    if(distanceToGoal(a)<radius&&Math.abs(a.y-a.gy)<(flower?.009:.087)) {
      const bite=min(patch.amount,0.216)
      a.hunger=clamp(a.hunger-bite*1.74)
      patch.amount-=bite
      if(flower) {a.x=safeX(patch.x);a.z=safeZ(patch.z);a.y=patch.y;a.onFlower=true}
      stay(a)
      state(a,'feed',1.43)
      report('feed',a,null,{patch:patch.id,food:patch.kind})
    } else state(a,'forage')
    return true
  }
  // Bodies cannot share one point. Once another animal holds the refuge,
  // arriving beside it counts, as it already does at a feeding place.
  const spot={x:0,z:0}
  let resting,taken
  function occupy(b) {if(b!==resting)taken=true}
  function crowding(a,p) {
    if(!p.clearance||a.climb||p.submerged||a.y>0.05||a.gy>0.05) return 0
    const reach=(p.kind==='mammal'?max(p.clearance,p.reach*.954):1.42*p.clearance)*a.rigLength
    // Two bodies side by side keep their centres about two reaches apart.
    if(distanceToGoal(a)>2*reach) return 0
    spot.x=a.gx;spot.z=a.gz
    resting=a;taken=false
    grid.visit(spot,2*reach,occupy)
    return taken?2*reach:0
  }
  function rest(a,p,name) {
    const place=name==='bask'?nearest(a,['stone','wood']):places.get(a.home)??nearest(a,p.refuge)
    a.patch=null
    a.settling=name
    if(place) {
      goTo(a,place)
      if(a.climb&&a.climb.stage!=='perch'||distanceToGoal(a)>0.085+crowding(a,p)||Math.abs(a.y-a.gy)>0.087) {state(a,'settle');return}
    }
    if(!place&&airborne(p)&&a.y>.05) {
      goal(a,a.x,a.z,0)
      state(a,'settle')
      return
    }
    stay(a)
    state(a,name,name==='sleep'?(sleepCycle(a.key,p.family)?.downTime>2?12.11:6.1):name==='bask'?3.74:2.08)
  }
  function school(a,p) {
    let vx=0,vz=0,x=0,z=0,y=0,separateX=0,separateZ=0,n=0
    const gap=p.clearance??(a.key==='roach'?.184:.071)
    grid.visit(a,p.social,(b,d2)=>{
      if(bodyCover(b)||!b.active||b.removed||!rules[b.key].submerged)return
      stats.neighbors++
      const d=max(.00001,sqrt(d2+(a.y-b.y)**2))
      if(d<gap) {
        const weight=(1-d/gap)**1.37
        separateX+=(d2<.000001?cos(a.phase):(a.x-b.x)/d)*weight
        separateZ+=(d2<.000001?sin(a.phase):(a.z-b.z)/d)*weight
      }
      if(a.key!==b.key)return
      vx+=cos(b.heading);vz+=sin(b.heading)
      x+=b.x-a.x;z+=b.z-a.z;y+=b.y-a.y
      n++
    })
    if(n===0&&!separateX&&!separateZ)return false
    const div=max(1,n),bias=.18*sin(.71*clock+a.phase)
    let dx=cos(a.heading+bias)+.66*vx/div+.96*x/div+4.8*separateX
    let dz=sin(a.heading+bias)+.66*vz/div+.96*z/div+4.8*separateZ
    const pad=min(p.speed,.31*min(maxX-minX,maxZ-minZ))
    dx+=3*(clamp((minX+pad-a.x)/pad)-clamp((a.x-maxX+pad)/pad))
    dz+=3*(clamp((minZ+pad-a.z)/pad)-clamp((a.z-maxZ+pad)/pad))
    const k=1.19*p.speed/max(.001,hypot(dx,dz))
    goal(a,a.x+dx*k,a.z+dz*k,clamp(a.y+.32*y/div+.012*sin(1.81*clock+a.phase),-.245,-.065))
    state(a,'group',.71)
    return true
  }
  // Grazers crop and ground birds peck where they stand. Others look about.
  function pause(a,p,quiet) {
    stay(a)
    const eats=a.y<.05&&(p.kind==='mammal'?/\bgrass\b/.test(p.food??''):p.kind==='bird'&&/\b(grain|seed)\b/.test(p.food??''))
    if(eats&&random()<.72) state(a,'feed',(p.kind==='bird'?1.4:7)*(.6+random())*(.4+quiet))
    else state(a,'idle',(.9+random()*4.2)*(.4+quiet))
  }
  // Drift away from everyone inside the wider gap, on ground that is free.
  // Animals already between neighbours on both sides stay where they are.
  function part(a,p,gap) {
    let x=0,z=0
    grid.visit(a,gap,(b,r2)=>{
      if(b===a||!b.active||b.removed||bodyCover(b)||rules[b.key].juvenile||
        b.key!==a.key&&!groupRelated(a,b))return
      stats.neighbors++
      const d=sqrt(r2),weight=1-d/gap
      if(weight<=0)return
      x+=(d>1e-5?(a.x-b.x)/d:cos(a.phase))*weight
      z+=(d>1e-5?(a.z-b.z)/d:sin(a.phase))*weight
    })
    if(hypot(x,z)<.16)return false
    const away=atan2(z,x),reach=min(gap*.7,p.speed*3)
    for(const turn of [0,.6,-.6,1.2,-1.2]) {
      const gx=a.x+reach*cos(away+turn),gz=a.z+reach*sin(away+turn)
      if(gx<=minX||gx>=maxX||gz<=minZ||gz>=maxZ||walkable&&!walkable(gx,gz,a))continue
      goal(a,gx,gz,a.y>.05?a.y:0)
      state(a,'wander',1.6+random())
      return true
    }
    return false
  }
  function wander(a,p) {
    if(p.submerged&&p.social&&school(a,p))return
    const parent=leaderFor(a,p)
    if(parent) {follow(a,parent,p);return}
    const neighbor=byId.get(a.senses.same)
    const quiet=p.submerged||a.y>.05?0:p.calm??calm
    // Close up from further off and then stay a while. Without this gap
    // an animal beside its neighbour sets off and turns back at once.
    const wide=p.submerged?1:p.spread??spread
    const gap=wide*(quiet?p.social*(a.state==='group'?.42:.42+.62*quiet):p.social*.36)
    if(wide>1&&p.social&&!(a.until>clock&&a.state==='wander')&&part(a,p,.42*wide*p.social))return
    if(p.social&&neighbor&&distance(a,neighbor)>gap&&!neighbor.hidden&&
      distance(a,neighbor)<p.social*1.8*wide&&!pursuits.has(neighbor.state)) {
      const beside=p.social*0.33*wide
      const x=neighbor.x+neighbor.vx*0.38+beside*cos(a.phase)
      const z=neighbor.z+neighbor.vz*0.38+beside*sin(a.phase)
      goal(a,x,z,neighbor.y+0.012*sin(a.phase))
      a.trailSpeed=undefined
      state(a,'group',0.71)
      return
    }
    if(a.until>clock&&a.state==='wander'&&distanceToGoal(a)>0.041) return
    if(quiet&&(a.state==='group'||random()<.3+.55*quiet&&a.state!=='feed'&&a.state!=='idle')) {
      pause(a,p,quiet)
      return
    }
    const fly=airborne(p)&&(p.aloft||p.kind!=='bird')
    if(fly&&p.aloft&&p.attack==='snatch') {
      state(a,'wander',1.8)
      return
    }
    if(!fly&&a.y<=0.042&&random()<0.27) {
      stay(a)
      state(a,'idle',0.61+random()*1.23)
      return
    }
    const turn=a.heading+(random()-0.5)*(fly?1.63:4.7*(1-.68*quiet))
    const radius=p.speed*(1.15+1.92*random())
    const h=fly?p.air*(0.78+0.41*random()):p.submerged?-0.087-0.073*random():0
    const x=a.x+radius*cos(turn),z=a.z+radius*sin(turn)
    const back=x<=minX||x>=maxX||z<=minZ||z>=maxZ||distance(a,{x:a.baseX,z:a.baseZ})>p.vision*1.59
    goal(a,back?a.baseX+0.22*radius*cos(a.phase):x,back?a.baseZ+0.22*radius*sin(a.phase):z,h)
    state(a,'wander',1.4+random()*1.6)
  }

  function pursue(a,b,p) {
    const d=distance(a,b),old=a.target
    if(old!==b.id) report('spot',a,b)
    a.target=b.id
    a.patch=null
    b.wake=true
    const style=p.attack
    const high=style==='dive',spring=style==='pounce',snatch=style==='snatch',tongue=style==='tongue'
    const intercept=snatch&&p.aloft
    const fishing=a.key==='otter'&&rules[b.key].submerged
    // A wader keeps its feet on the bed. The target depth belongs to
    // the bill, not to the bird's root. A diver follows the fish instead.
    const wading=style==='peck'&&p.wades
    const stab=wading&&rules[b.key].submerged
    const contact=stab?.418:wading?.36:style==='peck'?p.reach*.83:fishing?.417*a.rigLength:p.reach
    // A high fox pounce begins further out than the low feline spring.
    const mousing=spring&&a.key==='red-fox'
    const commit=mousing?contact+1:wading?contact+.037:high?max(0.82,p.air*0.72):spring?contact+0.674:intercept?contact+p.dash*.104:
      snatch?contact+0.135:contact+p.hit*(tongue?0.41:0.79)
    const fly=high||snatch
    // Follow a submerged fish down. The bite, miss test and return
    // to the surface must use the same height as the visible swimmer.
    const y=high?max(0.41,min(p.air,0.42*d+0.34)):snatch||fishing?b.y:0
    const facing=atan2(b.z-a.z,b.x-a.x)
    const windup=wading?.267:mousing?.334:high?0.02:spring?0.13:intercept?0:snatch?0.008:tongue?0.021:0.085
    const speed=intercept?clamp(a.moving,p.speed,p.dash):0
    const effort=wading?.133:mousing?foxFlight:high?0.447:spring?0.344:intercept?max(.005,(d-contact)/speed):snatch?0.064:tongue?0.067:0.105
    const duration=windup+effort
    const moving=high||spring||snatch||fishing
    // Predict only the last observed velocity. Once the strike starts,
    // a sidestep or an occluding object can make the hunter miss.
    const lead=stab?duration:moving?min(duration,d/p.dash):tongue&&d>commit?min(.192,d/p.dash):0
    // A long leap aims slightly beyond a small animal, anticipating
    // an escape away from the launch point. The target can still
    // stop, turn or reach cover. Never steer a committed leap.
    const extra=mousing?min(.148,rules[b.key].dash*effort*.367):0
    const x=b.x+b.vx*lead+extra*cos(facing),z=b.z+b.vz*lead+extra*sin(facing)
    const angle=atan2(z-a.z,x-a.x)
    if(d<=commit&&!a.aloft&&!(a.launch?.off===false)&&Math.abs(wrap(facing-a.heading))<0.515&&
      (high||stab&&a.y<.024&&b.y>=-.288||Math.abs(a.y-b.y)<(snatch?max(0.068,p.hit*2,intercept?d*.91:0):tongue?0.154:0.074))) {
      const advance=tongue||wading?0:clamp(hypot(x-a.x,z-a.z)-contact,mousing?0:moving?-0.038:-0.016,fishing?.188:moving?commit:0.013)
      const reachX=safeX(a.x+advance*cos(angle)),reachZ=safeZ(a.z+advance*sin(angle))
      // A committed leap may not land where the host forbids walking.
      if(fly||!walkable||walkable(reachX,reachZ,a)) {
      // Only predict motion observed before launch. The head can reach
      // further than the stance width but the feet cannot slide after it.
      const reach=wading?clamp(hypot(x-a.x,z-a.z),.26*a.rigLength,.593*a.rigLength):contact
      const billY=stab?clamp(b.y+clamp(b.vy*lead,-.065,.047),-.266,-.021):0
      a.attack={start:intercept?clock-tick:clock,x:a.x,z:a.z,y:a.y,tx:reachX,tz:reachZ,ty:fly||fishing?b.y:0,
        angle,reach,billY,windup,effort,duration,style,heading:a.heading}
      if(wading)a.attack.watch=a.state==='pursue'?min(.29,clock-a.since):0
      goal(a,reachX,reachZ,a.attack.ty)
      state(a,style,duration)
      report('strike',a,b,{style})
      return
      }
    }
    const gap=fly?0:wading?.378:contact*0.58
    goal(a,wading?b.x-gap*cos(facing):x-gap*cos(angle),wading?b.z-gap*sin(facing):z-gap*sin(angle),y)
    // Stay low right up to a mouse dive. A two-tick sprint here
    // releases the loaded feet and points the nose above the prey.
    state(a,mousing&&b.state!=='flee'||spring&&d>commit*1.09?'stalk':'pursue')
    if(!fly&&d<commit&&Math.abs(wrap(facing-a.heading))>=0.515) {stay(a);a.gy=y}
  }
  function catchPrey(a,b,p) {
    a.attack=null
    a.target=null
    b.pickup={x:b.x,z:b.z,y:b.y,heading:b.heading}
    a.carry=b.id;b.captor=a.id
    b.target=null;b.attack=null;b.patch=null;b.alarm=null;b.climb=null;b.launch=null
    if(b.mate!=null) separate(b)
    if(b.carry!=null) releasePrey(b)
    state(b,'carried')
    b.hidden=false
    const carry=p.attack==='dive'||p.attack==='snatch'
    const supported=a.key==='otter'&&b.key==='roach'
    a.consumeAt=clock+(supported?otterMealSeconds:p.attack==='dive'?4.2:p.attack==='pounce'?1.84:carry?0.34:p.attack==='tongue'?0.183:0.79)
    if(carry) {
      if(p.attack==='dive') a.moving=0
      const speed=p.dash*0.92
      goal(a,a.x+speed*cos(a.heading),a.z+speed*sin(a.heading),p.air)
      state(a,'carry',a.consumeAt-clock)
    } else {
      stay(a)
      if(a.key==='otter')a.gy=0
      state(a,'eat',a.consumeAt-clock)
    }
    a.readyAt=clock+3.89
    stats.catches++
    report('catch',a,b,{style:p.attack})
  }
  function strike(a,p) {
    const attack=a.attack,b=byId.get(a.target)
    const t=clock-attack.start
    // The bill follows a moving fish through the preparatory crouch.
    // Once the neck uncoils, commit to that point even if the fish turns.
    if(attack.billY<0&&t<=attack.windup&&b&&!bodyCover(b)&&(!canSee||canSee(a,b,clock))){
      const dt=attack.duration-t+(b.lastTick===steps?0:tick)
      const dx=b.x+b.vx*dt-attack.x,dz=b.z+b.vz*dt-attack.z
      attack.angle=attack.heading+clamp(wrap(atan2(dz,dx)-attack.heading),-.67,.67)
      attack.reach=clamp(hypot(dx,dz),.26*a.rigLength,.593*a.rigLength)
      attack.billY=clamp(b.y+clamp(b.vy*dt,-.042,.042),-.266,-.021)
    }
    const u=clamp((t-attack.windup)/attack.effort)
    const progress=u*u*(3-2*u)
    const dive=attack.style==='dive',leap=attack.style==='pounce'
    const intercept=attack.style==='snatch'&&p.aloft
    const easing=leap||intercept?u:dive?1-(1-u)**1.43:progress
    a.x=attack.x+(attack.tx-attack.x)*easing
    a.z=attack.z+(attack.tz-attack.z)*easing
    a.y=attack.y+(attack.ty-attack.y)*(intercept?u*(2-u):progress)+(leap?4.905*attack.effort**2*u*(1-u):0)
    a.heading=attack.billY<0?attack.heading:attack.heading+wrap(attack.angle-attack.heading)*clamp(t/attack.duration*2)
    if(t+1e-8<attack.duration) return
    const angle=attack.billY<0?attack.angle:a.heading
    const gripX=a.x+attack.reach*cos(angle),gripZ=a.z+attack.reach*sin(angle)
    const error=b?hypot(gripX-b.x,gripZ-b.z,b.y-a.y-(attack.billY??0)):Infinity
    const cover=nearest(b??a,['burrow','hedge','grass','reed'],'cover')
    const protectedSpot=b&&cover&&cover.cover>=0.77&&distance(b,cover)<cover.radius&&b.y<0.084
    const tongueReach=attack.style==='tongue'&&b&&hypot(a.x-b.x,a.z-b.z,a.y+0.021-b.y)<attack.reach+1.75*p.hit&&
      Math.abs(wrap(atan2(b.z-a.z,b.x-a.x)-a.heading))<0.68
    const caught=b&&b.active&&!bodyCover(b)&&!protectedSpot&&(error<=p.hit||tongueReach)&&(!canSee||canSee(a,b,clock))
    a.recentStrike=attack
    if(caught) catchPrey(a,b,p)
    else {
      report('miss',a,b,{style:p.attack,reason:protectedSpot?'cover':!b||bodyCover(b)?'hidden':'out of reach'})
      a.readyAt=clock+1.91;a.attack=null;a.target=null
      if(dive||attack.style==='snatch') goal(a,a.x+p.speed*cos(a.heading),a.z+p.speed*sin(a.heading),p.air)
      else stay(a)
      if(a.key==='otter')a.gy=0
      state(a,'recover',dive?1.31:0.712)
    }
    if(intercept) {
      // Test at the instant the bill passes the insect. Carry the
      // remaining distance through this tick even if the hunter misses.
      const coast=(t-attack.duration)*clamp(a.moving,p.speed,p.dash)
      a.x=safeX(a.x+coast*cos(a.heading))
      a.z=safeZ(a.z+coast*sin(a.heading))
    }
  }
  function decide(a,p) {
    stats.decisions++
    const conditions=siteAt(a)
    const active=attention(a,p,conditions)
    a.checked=clock
    if(!active) return
    const s=perceive(a,p)
    const threat=s.threat!=null?byId.get(s.threat):s.player
    if(threat&&threat===s.player&&!herding.assigned(a)&&farm.guard(a,p,s.player,clock))return
    if(threat) retreat(a,p,threat)
    if(recover(a,p)) return
    if(a.carry!=null) return
    if(a.state==='court'&&tend(a)) return
    if(a.state==='leave') return
    if(herding.assigned(a)&&herding.steer(a,p))return
    if((p.family||p.kind==='bird')&&farm.care(a,p,clock,conditions))return
    if(a.until>clock&&['recover','feed','rest','nest','sleep','bask'].includes(a.state)) {
      if(a.patch!=null&&places.has(a.patch)&&a.state==='feed') {
        const s=places.get(a.patch)
        goTo(a,s)
        if(a.state==='feed'&&s.kind==='flower') {a.x=safeX(s.x);a.z=safeZ(s.z);a.y=s.y}
      }
      return
    }
    if(a.energy<0.158) {rest(a,p,'sleep');return}
    if(a.energy<0.297&&a.hunger<0.67) {rest(a,p,'rest');return}
    const prey=byId.get(s.prey)
    if(prey) {pursue(a,prey,p);return}
    a.target=null
    if(breed(a,byId.get(s.mate),p)) return
    if(a.hunger>=0.389&&forage(a,p)) return
    // Keep walking to the chosen stone. Give up if it cannot be reached.
    const toStone=a.state==='settle'&&a.settling==='bask'&&clock-a.since<12
    if(p.bask&&conditions.weather==='sun'&&(toStone||random()<0.084)) {rest(a,p,'bask');return}
    if(a.until>clock&&a.state==='idle') return
    a.patch=null
    wander(a,p)
  }
  function hop(a,p,dt) {
    let flight=a.hop
    if(!flight) {
      const dx=a.gx-a.x,dz=a.gz-a.z,d=hypot(dx,dz)
      const last=a.recentHop
      const pause=a.state==='flee'?.048:a.state==='pursue'?.088:.287
      if(statesAtRest.has(a.state)||d<.011||last&&clock<last.at+last.duration+pause) {
        a.moving=0
        if(a.target!=null) {
          const b=byId.get(a.target)
          if(b)a.heading+=clamp(wrap(atan2(b.z-a.z,b.x-a.x)-a.heading),-dt*11,dt*11)
        }
        return
      }
      const turn=wrap(atan2(dz,dx)-a.heading)
      a.heading=wrap(a.heading+clamp(turn,-dt*11,dt*11))
      if(Math.abs(turn)>.54)return
      const maxStep=a.key==='tree-frog'?.086:a.key==='marsh-frog'?.158:.121
      const reach=a.state==='pursue'?max(0,d-p.reach*.317):d
      const stride=min(maxStep*a.scale,reach)
      if(stride<.004)return
      const tx=safeX(a.x+dx/d*stride),tz=safeZ(a.z+dz/d*stride)
      if(walkable&&!walkable(tx,tz,a)) {stay(a);a.until=clock;return}
      const duration=clamp(sqrt(8*.253*stride/9.81),.087,.207)
      flight=a.hop={at:clock+.026,x:a.x,z:a.z,tx,tz,y:a.y,ty:a.gy,duration}
    }
    const u=clamp((clock-flight.at)/flight.duration)
    a.x=flight.x+(flight.tx-flight.x)*u
    a.z=flight.z+(flight.tz-flight.z)*u
    a.y=flight.y+(flight.ty-flight.y)*u+4.905*flight.duration**2*u*(1-u)
    a.moving=u<1?hypot(flight.tx-flight.x,flight.tz-flight.z)/flight.duration:0
    if(u>=1) {a.hop=null;a.recentHop=flight;a.nextThink=clock}
  }
  function motion(a,p,dt) {
    const airborn=airborne(p)
    const leaving=airborn&&(a.state==='carry'||a.state==='recover')&&p.attack==='dive'
    const signalling=a.key==='lesser-glow-worm'&&a.state==='wander'
    const sweeping=signalling||airborn&&p.aloft&&p.attack==='snatch'&&
      (a.state==='wander'||a.state==='carry'||a.state==='recover')
    const flightTime=clock-a.since
    let flightAngle=null
    if(leaving||sweeping) {
      // Steer on the *unclamped* tangent. Steering towards a clipped goal
      // can freeze a bird in a corner. Look ahead by a turn radius and
      // choose the side with room to complete a bank before reaching it.
      const cx=(minX+maxX)*0.5,cz=(minZ+maxZ)*0.5
      const rx=maxX-cx,rz=maxZ-cz,span=min(rx,rz)
      const c=cos(a.heading),s=sin(a.heading)
      const look=min(span*.92,p.speed*1.16)
      const u=(a.x-cx+c*look)/rx,v=(a.z-cz+s*look)/rz
      const risk=clamp((max(Math.abs(u),Math.abs(v))-.728)*3.68)
      const center=wrap(atan2(cz-a.z,cx-a.x)-a.heading)
      const rate=max(1.48,min(4.57,p.speed*1.642/span))
      const avoid=clamp(2.42*center,-rate,rate)
      const turn=signalling?1.31*sin(2.518*clock+a.phase):sweeping?.59*sin(1.46*clock+a.phase):-.437*clamp((flightTime-.18)/.88)
      flightAngle=wrap(a.heading+dt*(turn+risk*(avoid-turn)))
      const length=p.speed*0.68
      const altitude=signalling?p.air*(.92+.288*sin(2.161*clock+a.phase)+.084*cos(4.64*clock-a.phase)):
        sweeping?p.air*(.603+.149*sin(1.967*clock+a.phase)):.76*p.air
      goal(a,a.x+length*cos(flightAngle),a.z+length*sin(flightAngle),altitude)
    }
    const dx=a.gx-a.x,dz=a.gz-a.z,d=hypot(dx,dz),goalY=a.gy
    const running=['flee','flush','leave','pursue','carry','recover'].includes(a.state)
    const distant=d>0.42&&a.state!=='stalk'
    const stalking=a.state==='pursue'&&p.attack==='peck'&&p.wades&&d<.981
    const glide=a.aloft||airborn&&!stalking&&(a.y>0.077||goalY>0.079||distant&&a.state!=='wander'&&a.state!=='idle')
    const driven=a.state==='herd'||a.state==='drive'
    const liftTime=leaving?departureSpan(a.key):0
    const thrust=!leaving?0:liftTime?departure(flightTime-.046,liftTime):clamp((flightTime-.046)/.246)
    const speed=stalking?.944:driven?a.driveSpeed:a.state==='group'&&a.trailSpeed!=null?a.trailSpeed:
      (leaving?min(p.speed*0.962,0.82*min(maxX-minX,maxZ-minZ))*thrust:running?p.dash:a.state==='stalk'?p.speed*0.58:glide?max(p.speed,p.dash*0.52):p.speed)*a.rigLength
    const home=statesAtRest.has(a.state)
    const steering=p.clearance&&p.kind==='mammal'&&!pursuits.has(a.state)
    const bend=steering&&!home&&a.state!=='drive'?avoid(a,p,dx,dz,d,speed):0
    const target=byId.get(a.target)
    if(flightAngle!=null) a.heading=flightAngle
    else if(a.face!=null&&d<.025)a.heading=wrap(a.heading+clamp(wrap(a.face-a.heading),-3.1*dt,3.1*dt))
    else if(d>0.0007||target) {
      const angle=target&&d<0.024?atan2(target.z-a.z,target.x-a.x):atan2(dz,dx)+bend
      const groundTurn=p.clearance&&p.kind==='mammal'?(running?5.52:3.39)/max(.78,sqrt(p.clearance/.36)):0
      const turn=dt*(glide?5.3:groundTurn||(running?9.8:6.42))
      a.heading=wrap(a.heading+clamp(wrap(angle-a.heading),-turn,turn))
    }
    const alignment=clamp((dx*cos(a.heading-bend)+dz*sin(a.heading-bend))/max(d,0.001),0,1)
    // A drive order can stop at an exact slot. Braking must still work
    // when the requested speed is zero, or a stationary sheep keeps
    // walking in place and cannot drop to a distant simulation tier.
    const braking=driven?max(speed,p.speed):speed
    const rate=clamp((leaving?p.speed*4.31:braking*(running?4.36:3.25))*dt,0.0015,max(0.0015,p.dash))
    // A small bird brakes with its wings and settles onto one spot.
    const settling=a.aloft?.1+sqrt(10.7*d):Infinity
    const want=home&&!a.aloft?0:min(settling,speed*(steering?alignment*(1-Math.abs(bend)*.354):0.14+0.86*alignment),d/dt,sweeping?p.speed*1.08:Infinity)
    a.moving+=clamp(want-a.moving,-1.69*rate,rate)
    if((!home||a.aloft)&&d>0.00001) {
      const step=min(d,dt*a.moving)
      const toward=bend?0:steering?clamp(.056+step/d):clamp(0.59+step/d*0.42)
      const spacing=personalSpace(a,p),push=dt*max(p.speed,p.clearance??0)*0.82
      const x=safeX(a.x+step*((1-toward)*cos(a.heading)+toward*dx/d)+spacing.x*push)
      const z=safeZ(a.z+step*((1-toward)*sin(a.heading)+toward*dz/d)+spacing.z*push)
      if(!walkable||glide||walkable(x,z,a)) {a.x=x;a.z=z}
      else {
        const s=(a.index%2?1:-1)*1.12,c=cos(a.heading+s),v=sin(a.heading+s)
        if(walkable(safeX(a.x+c*step),safeZ(a.z+v*step),a)) {a.x=safeX(a.x+c*step);a.z=safeZ(a.z+v*step)}
        else {a.until=clock;a.moving=0;stay(a)}
      }
    }
    // A ground-feeding bird flies in, flares, then settles on its feet.
    const lift=a.aloft?min(p.air*.72,.61*max(0,d-.008)):glide&&goalY<0.066&&d>0.31&&a.state!=='wander'?min(p.air,0.535*(d-0.31)):0
    const wantY=goalY+lift
    const rise=dt*(a.aloft&&wantY<a.y?min(p.dash*.71,.22+6.1*(a.y-goalY)):a.aloft?min(p.dash*.63,.27+8.3*(wantY-a.y)):glide?p.dash*0.71:max(0.35,speed))
    if(leaving) {
      const h=clamp((flightTime-0.069)/1.84)
      const launch=clamp((flightTime-0.064)/0.533)
      const origin=a.recentStrike?.ty??0
      a.y=origin+(wantY-origin)*(0.137*launch*launch*(3-2*launch)+0.863*h*h*(3-2*h))
    } else if(sweeping) {
      // Pull up gradually after intercepting an insect instead of
      // snapping to cruise altitude in the last frame of the catch.
      const lift=clamp((wantY-a.y)*min(3.76,1/dt),-.55*p.speed,.55*p.speed)
      const vy=clamp(a.vy,-.55*p.speed,.55*p.speed)
      a.y=max(.034,a.y+(vy+clamp(lift-vy,-dt*8.15,dt*8.15))*dt)
    } else if(p.aloft&&p.attack==='snatch'&&a.state==='pursue') {
      a.y+=clamp((wantY-a.y)*min(1,dt*p.dash/max(.126,d*.831)),-rise,rise)
    } else if(a.aloft) {
      // Round off the climb into the approach. Never sink below the perch.
      const step=clamp(wantY-a.y,-rise,rise),bend=21*dt*dt
      const y=a.y+(a.launch&&clock-a.launch.at<1.4*tick?step:clamp(step,a.vy*dt-bend,a.vy*dt+bend))
      a.y=a.y>=goalY?max(goalY,y):y
    } else a.y+=clamp(wantY-a.y,-rise,rise)
    const hovering=a.onFlower&&(a.key==='hawk-moth'||a.key==='hoverfly')
    const flap=hovering||airborn&&(a.y>0.052||wantY>0.081||a.state==='flush')&&
      (!home||a.state==='carry')&&!(a.patch!=null&&distanceToGoal(a)<0.036&&Math.abs(a.y-a.gy)<0.04)
    a.wing=clamp(a.wing+dt*(flap?4.81:-4.92))
  }

  // Small birds touch the ground only with their feet planted. A launch or
  // a hop is an event with fixed times. Draws between ticks reuse them.
  function touchDown(a,speed=0) {
    a.aloft=false;a.moving=0;a.hop=a.recentHop=a.release=null
    a.touch={at:clock,speed}
    a.print={x:a.x,z:a.z,heading:a.heading}
  }
  function perching(a,p,dt) {
    const gait=birdGait(a.key,p)
    if(!gait)return false
    if(!a.print) {
      a.print={x:a.x,z:a.z,heading:a.heading}
      // An arrival in mid-air has nothing to push against.
      if(a.y>.05&&a.patch==null&&a.home==null&&a.gy!==a.y)a.aloft=true
    }
    if(a.launch?.off===false) {
      a.moving=0
      a.wing=clamp(a.wing+7.3*dt)
      if(clock+1e-8<a.launch.at)return true
      a.aloft=a.launch.off=true;a.recentHop=null
      a.moving=max(0,a.launch.drift-4.36*p.dash*dt)
      return true
    }
    if(a.aloft) {
      motion(a,p,dt)
      a.wing=clamp(a.wing+7.3*dt)
      if(hypot(a.gx-a.x,a.gz-a.z)<.008&&Math.abs(a.y-a.gy)<.0005)touchDown(a,clamp((history.get(a).y-a.y)/dt,0,.6))
      return true
    }
    a.wing=clamp(a.wing-4.92*dt)
    if(a.hop)return hopAlong(a,gait)
    const home=statesAtRest.has(a.state),dx=a.gx-a.x,dz=a.gz-a.z,d=hypot(dx,dz)
    if(Math.abs(a.gy-a.y)>.05||!home&&d>.42&&!['wander','idle','stalk'].includes(a.state)) {
      a.launch={at:clock+gait.brace,speed:p.dash*.63,drift:p.dash*.35,off:false}
      a.moving=0
      return true
    }
    if(a.gy>.05||a.y>.05) {
      // Ride a moving twig. The grip follows, without a corrective hop.
      if(d<.09) {
        a.x+=dx;a.z+=dz;a.y=a.gy
        a.print.x+=dx;a.print.z+=dz
        a.recentHop=null
      }
      a.moving=0
      return true
    }
    a.y+=clamp(a.gy-a.y,-.35*dt,.35*dt)
    const running=['flee','pursue','recover','carry'].includes(a.state)
    if(!gait.hop&&!(gait.run&&running&&(a.recentHop||a.moving<.02))) {
      // Absorb the last hop before the next walking step.
      if(a.recentHop&&clock<a.recentHop.land+gait.load+tick) {a.moving=0;return true}
      a.recentHop=null
      return false
    }
    const speed=min(hopSpeed(gait),(running?p.dash:a.state==='stalk'?p.speed*.58:p.speed)*a.rigLength)
    const target=byId.get(a.target)
    const go=!home&&d>.011
    const aim=go?atan2(dz,dx):target?atan2(target.z-a.z,target.x-a.x):a.face??a.heading
    const turn=wrap(aim-a.heading)
    if(!go&&Math.abs(turn)<.26) {a.moving=0;return true}
    // Pivot on the spot before travelling back over the shoulder.
    const pivot=!go||Math.abs(turn)>1.19
    const length=pivot?0:d/Math.ceil(d/clamp(speed*(gait.swing+gait.load),gait.min,gait.max))
    const dwell=pivot?.03:max(0,length/speed-gait.swing-gait.load)
    const last=a.recentHop,ready=last?last.land+dwell:clock
    a.moving=pivot?0:speed
    if(ready>clock+1e-8)return true
    const tx=safeX(a.x+(d>0?dx/d*length:0)),tz=safeZ(a.z+(d>0?dz/d*length:0))
    if(walkable&&!walkable(tx,tz,a)) {stay(a);a.until=clock;a.moving=0;return true}
    const at=max(clock,ready)+gait.load
    a.hop={at,land:at+gait.swing*sqrt(clamp(length/gait.min,.45,1)),x:a.x,z:a.z,tx,tz,
      h:a.heading,turn:clamp(turn,-1.19,1.19),from:a.print}
    return true
  }
  function hopAlong(a,gait) {
    const h=a.hop,u=clamp((clock-h.at)/(h.land-h.at))
    a.x=h.x+(h.tx-h.x)*u;a.z=h.z+(h.tz-h.z)*u
    a.heading=wrap(h.h+h.turn*u*u*(3-2*u))
    if(u===1) {
      a.hop=null;a.recentHop=h
      a.print={x:a.x,z:a.z,heading:a.heading,lead:true}
    }
    return true
  }

  const statesAtRest=new Set(['feed','eat','rest','nest','sleep','shelter','hidden','watch','bask','withdraw','freeze','burrow','idle',
    'bark','nurse','suckle','wallow','roll','ruminate','display','dust-bathe'])
  function remember(a,span) {
    const sample=history.get(a)
    // An early update arrives while the last segment is still on screen.
    // Start the next one from what is shown, not from where it would end.
    const k=sample.span>0?clamp((clock-sample.stamp)/sample.span):1
    if(k<1-1e-6) {
      sample.x+=(a.x-sample.x)*k;sample.y+=(a.y-sample.y)*k;sample.z+=(a.z-sample.z)*k
      sample.heading+=wrap(a.heading-sample.heading)*k
      sample.distance+=(a.distance-sample.distance)*k
      sample.stridePhase+=(a.stridePhase-sample.stridePhase)*k
      sample.climbTravel=sample.climb===a.climb?sample.climbTravel+(a.climbTravel-sample.climbTravel)*k:a.climbTravel
      sample.climbYaw=sample.climb===a.climb?sample.climbYaw+(a.climbYaw-sample.climbYaw)*k:a.climbYaw
    } else {
      sample.x=a.x;sample.y=a.y;sample.z=a.z;sample.heading=a.heading
      sample.distance=a.distance;sample.stridePhase=a.stridePhase
      sample.climbTravel=a.climbTravel;sample.climbYaw=a.climbYaw
    }
    sample.stamp=clock;sample.span=span;sample.climb=a.climb
  }
  // Present the last two authoritative positions one tick apart. A host
  // drawing at 60 Hz (or in slow motion) never has to advance the decisions
  // more often. Interpolation also takes the short route across ±pi.
  function interpolate(id,out={},seconds=clock+remainder) {
    const a=byId.get(id)
    if(!a)return
    if(!Number.isFinite(seconds)) throw new TypeError('Expected finite display time')
    const old=history.get(a)
    const k=old.span>0?clamp((seconds-old.stamp)/old.span):1
    out.x=old.x+(a.x-old.x)*k
    out.y=old.y+(a.y-old.y)*k
    out.z=old.z+(a.z-old.z)*k
    out.heading=old.heading+wrap(a.heading-old.heading)*k
    out.distance=old.distance+(a.distance-old.distance)*k
    out.stridePhase=old.stridePhase+(a.stridePhase-old.stridePhase)*k
    const climb=a.climb
    out.climb=climb
    out.climbTravel=old.climb===climb?old.climbTravel+(a.climbTravel-old.climbTravel)*k:a.climbTravel
    out.climbYaw=old.climb===climb?old.climbYaw+(a.climbYaw-old.climbYaw)*k:a.climbYaw
    return out
  }
  function advance(a,dt,interval) {
    let p=rules[a.key]
    remember(a,dt)
    p=metabolism(a,p,dt)
    if(a.removed) return
    a.alert=clamp(a.alert-dt*0.41)
    const x=a.x,z=a.z,y=a.y,heading=a.heading,climbTravel=a.climbTravel,climbYaw=a.climbYaw
    if(a.carry!=null&&clock>=a.consumeAt) {
      const victim=byId.get(a.carry)
      if(victim) {report('eat',a,victim);remove(victim,'eaten')}
      a.carry=null
      a.hunger=clamp(a.hunger-0.65)
      a.energy=clamp(a.energy+0.14)
      if(a.state==='eat'||a.state==='carry') state(a,'idle')
      a.nextThink=clock
    }
    if(a.state==='leave') {
      if(distanceToGoal(a)<0.05||clock>=a.until) {remove(a);return}
    } else if(!a.attack&&!a.hop&&a.nextThink<=clock+1e-8) {
      decide(a,p)
      a.nextThink=clock+(a.target!=null||a.alarm!=null?2*tick:interval)
    }
    if(a.attack) {
      strike(a,p)
      if(airborne(p)&&p.attack!=='peck') a.wing=1
    } else if(!a.hidden) {
      if(p.attack==='tongue') hop(a,p,dt)
      else if(!climbMotion(a,p,dt)&&!perching(a,p,dt)) {motion(a,p,dt);separateBodies(a,p,dt)}
    }
    a.vx=(a.x-x)/dt;a.vz=(a.z-z)/dt;a.vy=(a.y-y)/dt
    if(p.air) {
      // Smooth steering on the same clock as the trajectory. Hiding an
      // animal or skipping a draw must not change its bank on re-entry.
      const bank=clamp(-.154*wrap(a.heading-heading)/dt,-.472,.472)
      const pitch=clamp(.489*atan2(a.vy,max(.61,hypot(a.vx,a.vz))),-.646,.395)
      a.bank+=(bank-a.bank)*(1-Math.exp(-7.3*dt))
      a.pitch+=(pitch-a.pitch)*(1-Math.exp(-14.6*dt))
    }
    const onClimb=a.climb&&a.climb.stage!=='approach'
    const travelled=onClimb?Math.abs(a.climbTravel-climbTravel):hypot(a.x-x,a.z-z)
    a.distance+=travelled
    a.turnRate=wrap(a.heading-heading)/dt
    // A turn in place still needs footfalls, but adds no path distance.
    const turn=onClimb?a.climbYaw-climbYaw:dt*a.turnRate
    const tread=hypot(travelled/a.rigLength,turn*(onClimb?p.reach*.64:pivotRadius(p)))
    if(tread>0) a.stridePhase+=tread/strideLength(a.key,p,a.state,onClimb?p.speed:travelled/(a.rigLength*dt))
    stats.moves++
  }
  function carry(a) {
    const b=byId.get(a.carry)
    if(!b) {a.carry=null;return}
    if(b.lastTick!==steps)remember(b,(steps-b.lastTick)*tick)
    const p=rules[a.key],x=p.attack==='dive'?0.009:p.reach
    b.x=safeX(a.x+cos(a.heading)*x);b.z=safeZ(a.z+sin(a.heading)*x)
    b.y=a.y+(p.attack==='dive'?0.016:0.034)
    b.vx=a.vx;b.vz=a.vz;b.vy=a.vy
    b.heading=a.heading
    b.lastTick=steps
    b.tier=a.tier
  }
  function populate() {
    if(clock+1e-8<nextArrival||!quotas.length) return
    nextArrival=clock+immigration
    for(const [key,n] of quotas) {
      const size=residents.get(key)??0
      if(size>n) {
        // Departures take time. Count the adults already on their way out.
        let candidate,excess=size-n
        for(const a of actors) if(a.key===key) {
          if(a.state==='leave') excess--
          else if(!candidate&&a.age>=1&&a.carry==null&&a.captor==null&&!a.attack&&!a.hop&&
            !a.brood&&a.mate==null) candidate=a
        }
        if(excess>0&&candidate) depart(candidate)
        continue
      }
      if(size>=n||actors.length>=limit) continue
      for(let attempt=0;attempt<6;attempt++) {
        const angle=random()*tau
        const border=random()<0.5
        const source=patches.find(p=>p.kind==='source'&&p.species===key)
        const x=source?safeX(source.x):border?(cos(angle)>0?minX:maxX):minX+random()*(maxX-minX)
        const z=source?safeZ(source.z):border?minZ+random()*(maxZ-minZ):(sin(angle)>0?minZ:maxZ)
        if(!status({x,z,key}).active||walkable&&!walkable(x,z,{key})) continue
        spawn({key,x,z,y:source?.y,heading:angle})
        break
      }
    }
  }
  function tickWorld() {
    steps++
    clock=steps*tick
    stats.ticks++
    if(site.weather==='rain') lastRain=clock
    const rainMemory=!!site.afterRain||clock-lastRain<28&&site.weather!=='rain'
    if(rainMemory!==!!weather.afterRain) {
      weather=rainMemory?{...site,afterRain:true,moisture:site.moisture??0.84}:site
      calendar.clear()
    }
    populate()
    for(const p of patches) if(p.amount<p.capacity) p.amount=min(p.capacity,p.amount+tick*p.regrowth)
    grid.clear()
    for(const a of actors) if(!bodyCover(a)&&!a.removed) grid.insert(a)
    if(herding.active())herding.plan()
    const count=actors.length
    for(let i=0;i<count;i++) {
      const a=actors[i]
      // Immigration inserts actors during this tick. Their first movement
      // interval starts here, so velocity needs to wait for the next tick.
      if(a.removed||a.captor!=null||a.lastTick===steps) continue
      let range=eye?d2(a,eye)+(a.y-(eye.y??0))**2:0
      for(const player of players) range=min(range,d2(a,player))
      const busy=a.attack||a.hop||a.target!=null||a.alarm!=null||a.carry!=null||a.mate!=null||
        a.state==='leave'||a.climb&&a.climb.stage!=='perch'||herding.working(a)||a.nursing
      const tier=busy||range<=near*near?0:range<=far*far?1:2
      const every=tier===0?1:tier===1?3:15
      if(tier===0&&a.tier!=='near') {a.nextThink=clock;a.wake=true}
      a.tier=tier===0?'near':tier===1?'middle':'far'
      if(!a.wake&&!busy&&(steps+a.index)%every!==0) continue
      a.wake=false
      const dt=(steps-a.lastTick)*tick
      a.lastTick=steps
      advance(a,dt,tier===0?4*tick:tier===1?0.31:1.41)
    }
    for(const a of actors) if(!a.removed&&a.carry!=null) carry(a)
    compact()
  }
  function step(seconds,context={}) {
    if(!(Number.isFinite(seconds)&&seconds>=0)) throw new RangeError('Expected non-negative elapsed seconds')
    if(context.site) setSite(context.site)
    eye=context.eye?point(context.eye,'eye'):null
    players=context.players??[]
    for(const p of players) {
      point(p,'observer')
      if(!((p.noise??1)>=0&&Number.isFinite(p.noise??1))) throw new RangeError('Invalid noise multiplier')
    }
    stats.ticks=stats.moves=stats.decisions=stats.neighbors=0
    stats.near=stats.middle=stats.far=stats.hidden=0
    remainder+=seconds
    const frames=Math.floor((remainder+1e-10)/tick)
    remainder-=frames*tick
    for(let i=0;i<frames;i++) tickWorld()
    for(const a of actors) {stats[a.tier]++;if(a.hidden)stats.hidden++}
    return stats
  }
  function despawn(id) {
    const result=remove(byId.get(id))
    compact()
    return result
  }
  return {
    actors,patches,stats,events,profiles:rules,step,spawn,despawn,setSite,addPatch,updatePatch,removePatch,
    herd:herding.herd,releaseHerd:herding.releaseHerd,
    interpolate,sampleClimb,get time(){return clock},get elapsed(){return clock+remainder},get site(){return {...weather}},
    [liveSite]:()=>weather,
    get:id=>byId.get(id),getPatch:id=>places.get(id),count:key=>residents.get(key)??0,
    drainEvents(){return events.splice(0)}
  }
}
