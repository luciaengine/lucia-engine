import {clamp,distance,wrap} from './wildlife-sites.js'
import {nursingPitch} from './hoof-breeds.js'

// Metres from the root, over the ground and outboard. These match the
// front teat on each adult mesh. A host needs no model loaded to simulate
// a pair. The sign of the third coordinate is chosen on approach.
const milk={
  horse:[-0.40129,0.82861,0.03849],
  'grey-horse':[-0.37661,0.83352,0.03745],
  'draft-horse':[-0.46286,0.75265,0.04082],
  pony:[-0.27881,0.4346,0.02709],
  donkey:[-0.30764,0.60655,0.03046],
  haflinger:[-0.37366,0.68434,0.035],
  friesian:[-0.41385,0.81116,0.03855],
  cow:[-0.4541,0.59464,0.06632],
  'simmental-cow':[-0.43767,0.49852,0.07492],
  'highland-cow':[-0.39897,0.25293,0.07871],
  'brown-swiss':[-0.4329,0.5153,0.07101],
  angus:[-0.43714,0.40921,0.07986],
  galloway:[-0.41541,0.34653,0.07819],
  jersey:[-0.35117,0.48173,0.05285],
  limousin:[-0.44904,0.5268,0.07796],
  sheep:[-0.14888,0.24203,0.02955],
  'heath-sheep':[-0.12531,0.25007,0.0266],
  merino:[-0.16481,0.22547,0.03104],
  'blackhead-sheep':[-0.18934,0.27073,0.03245],
  'shorn-sheep':[-0.14436,0.29183,0.02908],
  goat:[-0.17171,0.33366,0.02624],
  'pygmy-goat':[-0.10372,0.15306,0.01704],
  'boer-goat':[-0.20395,0.28544,0.02685],
  'alpine-goat':[-0.17012,0.3754,0.02631],
  'water-buffalo':[-0.47728,0.41062,0.08922],
  llama:[-0.22736,0.52529,0.03227],
  alpaca:[-0.16006,0.40052,0.02596],
}
// Neck base (forward, above ground), cervical length and muzzle
// length, in metres on the unscaled juvenile rig. A young animal
// stands further out as it grows, and reaches in with its head.
const nursingRig={
  foal:[0.25172,0.94093,0.47582,0.35524],
  'pony-foal':[0.15863,0.52527,0.26616,0.20615],
  'donkey-foal':[0.17639,0.63919,0.32035,0.2359],
  calf:[0.2553,0.66319,0.34163,0.25558],
  'simmental-calf':[0.23955,0.6526,0.31709,0.24661],
  'highland-calf':[0.20976,0.54422,0.28346,0.22859],
  lamb:[0.12599,0.32975,0.18607,0.12108],
  'goat-kid':[0.11015,0.3242,0.18331,0.09807],
  'buffalo-calf':[0.25984,0.67298,0.33822,0.26978],
  'llama-cria':[0.16546,0.57391,0.47969,0.16857],
  'alpaca-cria':[0.13479,0.47428,0.29969,0.12426],
}
const ruminants=new Set(['bull','ram','billy-goat','water-buffalo','alpaca','llama'])
const equids=new Set(['horse','donkey','mule','pony'])
const bathers=new Set(['hen','rooster','turkey','turkey-hen','guinea-fowl','domestic-quail','peahen'])
const {cos,sin,atan2,abs,min,max,hypot}=Math
const mud=['mud'],dust=['dust'],sand=['sand']
const baths=new Set(['roll','wallow','dust-bathe'])
const familyTime=new Set(['nurse','suckle','seek-milk'])
export function makeFarmCare({rules,byId,places,grid,nearest,goal,stay,state,report,leaderFor}){
  const pairs=new WeakMap()
  function free(a){
    return a.active&&!a.removed&&!a.hidden&&a.captor==null&&a.mate==null&&!a.attack&&a.alarm==null&&a.carry==null
  }
  function stop(a){
    const pair=pairs.get(a)
    if(!pair)return
    for(const partner of [pair.adult,pair.young]){
      pairs.delete(partner)
      partner.nursing=null
      partner.milkPoint=null
      partner.face=null
      if(familyTime.has(partner.state)){
        stay(partner)
        state(partner,'idle',.39)
        partner.nextThink=0
      }
    }
  }
  function nurse(a,p,now){
    if(!a.nursing){
      if(!p.juvenile||a.age>.51||a.hunger<.48||!nursingRig[a.key]||now<(a.milkAt??0))return false
      const adult=leaderFor(a,p)
      if(!adult||!free(adult)||!milk[adult.key]||adult.sex!=='f'||rules[adult.key].young!==a.key||
          adult.nursing||adult.hunger>.71||!['idle','rest','ruminate','feed','wander','group'].includes(adult.state)||
          distance(adult,a)>min(3.2,3*rules[adult.key].clearance+1.32))return false
      const lateral=(a.z-adult.z)*cos(adult.heading)-(a.x-adult.x)*sin(adult.heading)
      const pair={adult,young:a,side:lateral<0?-1:1,deadline:now+8,latched:false}
      pairs.set(a,pair)
      pairs.set(adult,pair)
      adult.nursing=a.nursing=adult.index+1
      adult.patch=a.patch=null
      stay(adult)
      state(adult,'nurse',8)
      state(a,'seek-milk',8)
      adult.wake=true
    }
    const pair=pairs.get(a),{adult,young,side}=pair
    if(now>=pair.deadline||!free(adult)||!free(young)||!p.juvenile&&a===young||young.age>.59||
        !familyTime.has(adult.state)||!familyTime.has(young.state)){
      young.milkAt=now+(pair.latched?22:4)
      stop(a)
      return true
    }
    if(a===adult||pair.latched)return true
    const [along,height,across]=milk[adult.key]
    const c=cos(adult.heading),s=sin(adult.heading)
    const tx=adult.x+adult.rigLength*along*c-side*across*s*adult.rigScale
    const tz=adult.z+adult.rigLength*along*s+side*across*c*adult.rigScale
    const yaw=adult.heading-side*(Math.PI/2+.727)
    const [root,h,neck,muzzle]=nursingRig[a.key]
    const heightDelta=height*adult.rigScale/a.rigScale-h
    const pitch=nursingPitch(heightDelta,neck,muzzle)
    const rise=heightDelta-muzzle*sin(pitch)-h*.016
    const span=Math.sqrt(max(.071*neck*neck,(.952*neck)**2-rise*rise))
    const lip=muzzle*cos(pitch)
    const length=(root+span*cos(.187)+lip*cos(.381))*a.rigLength
    const inward=side*(span*sin(.187)+lip*sin(.381))*a.rigScale
    const x=tx-length*cos(yaw)+inward*sin(yaw),z=tz-length*sin(yaw)-inward*cos(yaw)
    const error=hypot(a.x-x,a.z-z)
    if(error>max(.008,length*.028)){
      goal(a,x,z)
      return true
    }
    stay(a)
    a.face=yaw
    if(abs(wrap(yaw-a.heading))<.055&&a.moving<.15){
      pair.latched=true
      pair.deadline=now+5.73
      a.milkPoint={x:tx,y:height*adult.rigScale,z:tz}
      state(a,'suckle',5.73)
      state(adult,'nurse',5.73)
      report('suckle',a,adult)
    }
    return true
  }
  function feed(a,dt,now){
    if(a.state!=='suckle'||!pairs.get(a)?.latched)return
    if(now-a.since>.54&&now<a.until-.4){
      const amount=min(a.hunger,.09*dt)
      a.hunger-=amount
      const dam=pairs.get(a).adult
      dam.hunger=clamp(dam.hunger+amount*.069)
    }
  }
  // An observer can make a guard dog sound the alarm. A working dog
  // already has a job, and puppies retreat with their family.
  function guard(a,p,player,now){
    if(!player||p.family!=='farm-dog'||p.juvenile||!free(a))return false
    if(a.state!=='bark'&&now>=(a.barkAt??0)){
      stay(a);state(a,'bark',2.24)
      a.barkAt=now+5.42
      a.patch=null;a.target=null
      report('bark',a)
    }
    if(a.state==='bark'&&now>=a.until)state(a,'watch',.48)
    if(a.state==='bark'||a.state==='watch'){
      a.face=atan2(player.z-a.z,player.x-a.x)
      a.alert=.84
    }
    return true
  }
  function care(a,p,now,weather){
    if(a.state==='bark'&&a.until>now)return true
    if(a.nursing||p.juvenile&&free(a)){
      if(nurse(a,p,now))return true
    }
    if(p.juvenile||!free(a))return false
    const dry=weather.weather!=='rain'&&!weather.afterRain
    if(baths.has(a.state)){
      if(a.until>now){
        if(!places.has(a.patch)||a.state!=='wallow'&&!dry||a.energy<.18||a.hunger>.73){
          // Reverse the descent if still kneeling. Once down, allow
          // enough time to shift weight onto the feet and stand.
          const age=now-a.since,bird=a.state==='dust-bathe'
          const remaining=age<=(bird?2.12:2.71)?age:bird?2.82:4.03
          a.until=min(a.until,now+remaining)
        }
        return true
      }
      a.patch=null
      state(a,'idle',.51)
      return true
    }
    if(a.energy<.18||a.hunger>.73)return false
    if((a.state==='display'||a.state==='ruminate')&&a.until>now)return true
    if(a.until>now&&['feed','sleep','rest','nest','bask','idle'].includes(a.state))return false
    if(a.hunger>=.389||now<(a.careAt??0))return false
    if(ruminants.has(p.family)&&a.state==='feed'){
      stay(a)
      state(a,'ruminate',7.61+1.41*sin(a.phase))
      a.careAt=now+21
      return true
    }
    const grouse=a.key==='black-grouse'||a.key==='capercaillie'
    const hen=a.key==='indian-peacock'?'peahen':a.key==='turkey'?'turkey-hen':grouse?a.key:null
    if(hen&&dry&&a.sex==='m'&&a.age>=1){
      // A poult or another cock can be the closest flock member.
      const mate=byId.get(a.senses.mate)??byId.get(a.senses.same)
      if(mate?.key===hen&&mate.sex==='f'&&mate.age>=1&&free(mate)&&distance(a,mate)<2.78){
        stay(a)
        a.face=atan2(mate.z-a.z,mate.x-a.x)
        state(a,'display',12)
        a.careAt=now+27
        return true
      }
    }
    const kinds=p.family==='pig'?mud:!dry?null:equids.has(p.family)?sand:bathers.has(a.key)?dust:null
    if(!kinds||a.y>.03)return false
    const spot=nearest(a,kinds)
    if(!spot)return false
    const d=distance(a,spot)
    if(d>max(1.71,5.6*(p.clearance??.12)))return false
    let occupied=false
    grid.visit(spot,max(1.44,spot.radius*2),(b)=>{
      if(b!==a&&!b.removed&&b.patch===spot.id&&baths.has(b.state))occupied=true
    })
    if(occupied)return false
    a.patch=spot.id
    if(d>max(.05,spot.radius*.48)){
      goal(a,spot.x,spot.z)
      state(a,'settle')
      return true
    }
    const name=kinds===mud?'wallow':kinds===dust?'dust-bathe':'roll'
    stay(a);state(a,name,name==='dust-bathe'?12:16)
    a.careAt=now+41
    return true
  }
  return {care,guard,stop,feed}
}
