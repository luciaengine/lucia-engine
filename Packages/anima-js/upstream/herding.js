import {clamp, distance, point} from './wildlife-sites.js'

const {sin,cos,hypot,atan2,max,min,abs,sqrt}=Math
const stockFamilies=new Set(['ram','billy-goat','bull','water-buffalo','alpaca','llama'])

// Orders refer to actor instances. Reusing an id must never silently enrol
// the next animal. All targets are metres on the host's local ground chart.
export function makeHerding({byId,rules,bounds,goal,stay,state,report}){
  const orders=new Map(),duty=new Map()
  function releaseHerd(id){
    const order=orders.get(id)
    if(!order)return false
    for(const a of [order.dog,...order.members]){
      duty.delete(a)
      if(a.state==='herd'||a.state==='drive'){
        a.driveSpeed=0
        a.face=null
        stay(a)
        state(a,'idle')
      }
      a.nextThink=0
      a.wake=true
    }
    orders.delete(id)
    return true
  }
  function herd({dog:id,members:ids,target,radius}={}){
    const dog=byId.get(id)
    if(!dog||dog.key!=='border-collie'||dog.age<1)throw new RangeError('Expected an adult border collie')
    if(!Array.isArray(ids)||!ids.length||new Set(ids).size!==ids.length)throw new RangeError('Expected distinct herd members')
    const members=ids.map(key=>{
      const a=byId.get(key)
      if(!a||a.age<1||!stockFamilies.has(rules[a.key].family)||rules[a.key].juvenile)throw new RangeError('Expected adult grazing stock')
      if(duty.has(a)&&duty.get(a).dog!==dog)throw new RangeError('Stock is already assigned')
      return a
    })
    const {x,z}=point(target,'herd destination')
    if(x<bounds.minX||x>bounds.maxX||z<bounds.minZ||z>bounds.maxZ)throw new RangeError('Herd destination outside world')
    const gap=max(...members.map(a=>rules[a.key].clearance??.38))
    const deep=Math.ceil(members.length/Math.ceil(sqrt(members.length*1.35)))
    const across=Math.ceil(members.length/deep)
    const reach=gap*hypot((across-1)*.84,(deep-1)*1.69)
    radius??=max(1.16,reach+gap*1.4)
    if(!(Number.isFinite(radius)&&radius>reach+.35*gap))throw new RangeError('Insufficient room for herd')
    const startX=members.reduce((n,a)=>n+a.x,0)/members.length,startZ=members.reduce((n,a)=>n+a.z,0)/members.length
    const heading=atan2(z-startZ,x-startX),c=cos(heading),s=sin(heading)
    // Keep initial lateral order at the destination. Slots prevent a
    // pile-up and stop the lead sheep from doubling back through the flock.
    members.sort((a,b)=>(a.z-b.z)*c-(a.x-b.x)*s||a.index-b.index)
    const slots=new Map(members.map((a,i)=>{
      const col=Math.floor(i/deep),row=i%deep
      const side=(col-(across-1)/2)*gap*1.68
      const along=((min(deep,members.length-col*deep)-1)/2-row)*gap*3.38
      return [a,{x:x+along*c-side*s,z:z+along*s+side*c}]
    }))
    const status={dog:id,target:{x,z},radius,phase:'collect',inside:0,count:members.length}
    const order={dog,members,slots,c,s,gap,status,hand:0,rounding:false,gathered:false}
    releaseHerd(id)
    orders.set(id,order)
    for(const a of [dog,...members]){duty.set(a,order);a.nextThink=0;a.wake=true}
    return status
  }
  // Update the balance point from one simultaneous snapshot. The dog runs
  // an arc around the flock, takes pressure off as sheep reach the pen,
  // then faces the flock in a low hold. No actor is moved here.
  function plan(){
    for(const order of orders.values()){
      const {dog,members,c,s,gap,status}=order
      if(dog.removed||members.some(a=>a.removed)){releaseHerd(dog.id);continue}
      let x=0,z=0,inside=0
      for(const a of members){
        x+=a.x;z+=a.z
        if(distance(a,status.target)<=status.radius)inside++
      }
      x/=members.length;z/=members.length
      status.inside=inside
      let rear=0,left=0,right=0,lag=0,offset=0
      for(const a of members){
        const along=(x-a.x)*c+(z-a.z)*s,side=(a.z-z)*c-(a.x-x)*s
        const score=along+.57*abs(side)
        if(score>lag){lag=score;offset=side}
        rear=max(rear,along)
        left=min(left,side);right=max(right,side)
      }
      const dx=dog.x-x,dz=dog.z-z,depth=-(dx*c+dz*s),lateral=dz*c-dx*s
      const buffer=rear+gap+1.11,spread=max(right,-left)
      if(!order.hand)order.hand=lateral<0?-1:1
      if(depth<rear+.41&&abs(lateral)<spread+1.07)order.rounding=true
      if(depth>rear+.83)order.rounding=false
      const ready=dog.state==='herd'&&dog.active&&!dog.hidden&&dog.captor==null&&
        dog.alarm==null&&dog.energy>=.13&&dog.hunger<=.911
      const behind=depth>rear+.38&&depth<buffer+2.7&&abs(lateral)<spread+1.84
      // Crossing the pen rim again restores pressure. Fire the completion
      // event only once, even if an observer later scatters the flock.
      const settled=inside===members.length
      if(settled&&!order.gathered){
        order.gathered=true
        report('gathered',dog,null,{count:members.length})
      }
      status.phase=settled?'hold':ready&&behind?'drive':'collect'
      const flank=order.rounding?order.hand*(spread+gap+1.32):
        settled?0:clamp(offset*.68,-1.47,1.47)
      const back=order.rounding&&depth<0&&abs(lateral)<spread+.85?depth:buffer+(settled?.51:0)
      order.x=x;order.z=z
      order.dx=x-back*c-flank*s
      order.dz=z-back*s+flank*c
      order.pressure=ready&&behind?clamp((buffer+2.7-depth)/2.62,.27,1):0
    }
  }
  function steer(a,p){
    const order=duty.get(a)
    if(!order||a.energy<.13||a.hunger>.911)return false
    const {dog,c,s,slots,x,z,pressure,status}=order
    const worker=a===dog
    const slot=worker?{x:order.dx,z:order.dz}:slots.get(a)
    const range=distance(a,slot)
    a.patch=null;a.target=null
    state(a,worker?'herd':'drive')
    a.face=null
    if(worker){
      a.driveSpeed=min(p.dash*.78,range*(status.phase==='collect'?2.63:1.55))
      if(range<.115){
        a.face=atan2(z-a.z,x-a.x)
        a.driveSpeed=0
        stay(a)
      }else goal(a,slot.x,slot.z)
      return true
    }
    if(!pressure||range<.21||status.phase==='hold'&&range<order.gap+.34){
      stay(a)
      a.driveSpeed=0
      return true
    }
    const lag=(x-a.x)*c+(z-a.z)*s
    const push=clamp(1.16+.42*lag+.18*(2.67-distance(dog,a)),.48,1.77)
    a.driveSpeed=min(p.dash*.59,p.speed*push*(.51+.65*pressure),1.81*range)
    const along=(slot.x-a.x)*c+(slot.z-a.z)*s
    const side=(slot.z-a.z)*c-(slot.x-a.x)*s
    const gather=clamp(side,-.91,.91)
    const step=clamp(along,-1.24,1.54)
    goal(a,a.x+step*c-gather*s,a.z+step*s+gather*c)
    return true
  }
  function remove(a){if(duty.has(a))releaseHerd(duty.get(a).dog.id)}
  function working(a){
    const order=duty.get(a)
    return order&&(order.status.phase!=='hold'||a.moving>.01)
  }
  return {herd,releaseHerd,plan,steer,remove,assigned:a=>duty.has(a),working,active:()=>orders.size>0}
}
