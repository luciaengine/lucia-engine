import { Group, Vector3 } from 'three'
import { clamp, choice, number, random, smooth, vector, windHistory } from './math.js'
import { fireDebug, qualities } from './fire.js'
import { makeVolume } from './volume.js'
import { ashField } from './ash-field.js'
import { makeCloud } from './particles.js'

function route(points){
  if(!Array.isArray(points)||points.length<2)throw new TypeError('An ash path needs at least two points')
  const nodes=points.map(point=>new Vector3(...vector(point,3,'path point')))
  const lengths=new Float64Array(nodes.length)
  for(let i=1;i<nodes.length;i++){
    const d=nodes[i].distanceTo(nodes[i-1])
    if(d<1e-6)throw new RangeError('Repeated path point')
    lengths[i]=lengths[i-1]+d
  }
  const length=lengths[lengths.length-1]
  function at(distance,out) {
    const d=clamp(distance,0,length)
    let i=1
    while(lengths[i]<d && i<nodes.length-1)i++
    out.lerpVectors(nodes[i-1],nodes[i],(d-lengths[i-1])/(lengths[i]-lengths[i-1]))
    return out
  }
  return {length,at,nodes}
}
const gray={
  edge:[.006,.007,.012],body:[.136,.129,.143],core:[.642,.492,.326]
}

/**
 * A gravity-current visual along an authored terrain path. Dense lobes
 * stay on the terrain, entrained fines lift and take the ambient wind.
 */
export async function createAshFlow({
  renderer,quality='balanced',seed=6138,path=[[0,10,-16],[-1,6,-9],[1,1.3,1],[0,0,13]],
  width=9,duration=8,wind=[1.6,.1],intensity=1,smoke=1,debug='final',ground,sceneDepth
}={}) {
  choice(quality,qualities,'quality')
  number(width,'width',.001,1e5)
  number(duration,'duration',.01,3600)
  if(ground!==undefined&&typeof ground!=='function')throw new TypeError('ground must be a height sampler')
  const track=route(path)
  const object=new Group()
  const state={time:0,lit:true,power:1,progress:0,front:new Vector3()}
  object.name='FireyJS • pyroclastic current'
  let clock=0,mode=0,disposed=false,wx=0,wz=0,dust=1,stopped=-Infinity
  function set(changes) {
    const power=number(changes.intensity??intensity,'intensity',0,2)
    const soot=number(changes.smoke??dust,'smoke',0,2)
    const next=changes.debug===undefined?mode:fireDebug[choice(changes.debug,fireDebug,'debug')]
    if(changes.wind!==undefined) {
      vector(changes.wind,2,'wind')
      wx=clamp(changes.wind[0],-12,12);wz=clamp(changes.wind[1],-12,12)
    }
    intensity=power;mode=next;dust=soot
  }
  set({wind,intensity,smoke,debug})
  const tier=qualities[quality]
  const medium=ashField(track,width,quality)
  const count=quality==='preview'?30:quality==='balanced'?54:83
  let billows
  try {billows=await makeVolume({renderer,kind:'ash',capacity:1,count,medium,sceneDepth})}
  catch(e){medium.dispose();throw e}
  billows.tint(gray)
  const capacity=Math.ceil(124*tier.particles)
  let cloud
  try {cloud=await makeCloud({renderer,capacity,soot:true,sceneDepth,softDistance:width*.331})}
  catch(e){billows.dispose();medium.dispose();throw e}
  // The wisps sit behind the opaque head, which masks their intersections.
  cloud.mesh.renderOrder=4
  object.add(billows.mesh,cloud.mesh)
  const rand=random(seed)
  const fan=[0,-.331,.318,-.566,.582]
  const attrs=Float32Array.from({length:capacity*5},rand)
  const point=new Vector3()
  // A finite chord smooths the heading through a corner in the authored
  // route. Both the dense rolls and suspended dust use its horizontal basis.
  const behind=new Vector3(),ahead=new Vector3()
  const air=windHistory(true)
  let tx=0,tz=1
  function heading(distance){
    const step=Math.min(track.length*.18,width*.31)
    track.at(distance-step,behind)
    track.at(distance+step,ahead)
    const length=Math.hypot(ahead.x-behind.x,ahead.z-behind.z)
    tx=length>1e-8?(ahead.x-behind.x)/length:0
    tz=length>1e-8?(ahead.z-behind.z)/length:1
  }
  function update(seconds){
    if(disposed)return state
    number(seconds,'time',0)
    if(seconds<state.time)reset()
    const dt=seconds-state.time
    if(state.lit)clock+=dt
    state.time=seconds
    air.begin(seconds,wx,wz)
    const t=clock/duration
    const f=smooth(-.02,1.145,t)
    const travel=track.length*clamp(.426*t+.631*f)
    track.at(travel,state.front)
    state.progress=travel/track.length
    const fade=state.lit?1:1-smooth(0,2.4,seconds-stopped)
    state.power=intensity*fade*(1-smooth(.91,1.66,t))
    if(!state.power){
      billows.commit(0)
      cloud.commit(mode)
      return state
    }
    const pressure=clamp(intensity*.84,.04,1.18)
    const runout=smooth(.875,1.51,t)
    const span=width*(.545+.746*state.progress+.141*runout)
    const {size,origin}=medium
    heading(travel)
    medium.begin(state.front,travel,clock)
    billows.chamber(tx,tz)
    // The head and the two shoulders stay low on the terrain. Smaller
    // fingers overtake each other. The crown tips back as it ingests air.
    for(let i=0;i<34;i++){
      const a=i*5
      const u=i<5?0:(i-4)/29
      const nose=1-smooth(.043,.417,u)
      const reach=width*(2.583+.478*state.progress)
      const advance=travel-u*reach*(.639+.361*u)
      if(advance<0)continue
      track.at(advance,point)
      heading(advance)
      const spin=clock*(1.09+.421*attrs[a+2])+attrs[a+1]*17.24
      const radius=span*(.28+.127*attrs[a+1])*(1.0+.069*Math.sin(spin))
      const wake=1-.529*smooth(.28,1,u)
      const side=i<5?fan[i]:(attrs[a]-.5)*(.736+.559*nose)
      const lateral=span*(side+.069*Math.sin(spin*.84))
      const along=span*((attrs[a+3]-.5)*.148+nose*(.153*Math.cos(spin)-.296*side*side))
      const x=point.x+tz*lateral+tx*along
      const z=point.z-tx*lateral+tz*along
      const r=radius*(i<3?1.098:i<5?.743:1)
      const y=ground?ground(x,z):point.y
      const h=r*(.582+.58*attrs[a+4]+u*.277-.216*nose+.133*Math.sin(spin+.66))*(1-.18*runout)
      const ramp=u===0?1:smooth(0,width*.32,advance)
      const mass=pressure*ramp*wake
      const tilt=clamp((ahead.y-behind.y)/Math.max(.00001,ahead.distanceTo(behind)),-.794,.49)
      medium.lobe(x,y+h*.392,z,r,h,r*1.13,mass,.97,tx,tz,tilt*.831)
      // The leading edge drags a cooler fringe of dust across the rocks.
      if(i<10)medium.lobe(x+tx*.67*r,y+h*.089,z+tz*.67*r,r*.965,h*.438,r*.998,mass*.789,.633,tx,tz,tilt)
      if(i%3===0)medium.lobe(x-tx*.31*r,y+h*.914,z-tz*.31*r,r*.868,r*.96,r*.929,mass*.847,.171,tx,tz,tilt*.131)
    }
    // Newly shed material hangs over the track. Each parcel rises and
    // expands on its own clock instead of sliding downhill with the nose.
    for(let i=0;i<24;i++){
      const k=i*5
      const s=(i+attrs[k]*.793)/24*track.length
      const age=(travel-s)/width+Math.max(0,t-1)*1.62
      if(age<=0||age>3.86)continue
      const growth=smooth(.0,.63,age),rise=smooth(.0,2.88,age)
      const drift=air.over(age*1.39)
      track.at(s+width*.224*growth,point)
      heading(s)
      const side=(attrs[k+2]-.5)*width*(.79+.296*growth)
      const x=point.x+tz*side+width*.138*rise*clamp(drift.x,-4,4)
      const z=point.z-tx*side+width*.138*rise*clamp(drift.z,-4,4)
      const radius=width*(.208+.148*growth+.153*attrs[k+1])
      const y=point.y+radius*.67+width*(.267*growth+.32*rise)*(.65+.57*attrs[k+4])
      const strength=pressure*smooth(.0,.437,age)*(1-smooth(1.13,3.83,age))
      medium.lobe(x,y,z,radius,radius*1.268,radius*1.119,strength,.072,tx,tz)
    }
    // A continuous column keeps the source distinct from the moving front.
    track.at(0,point)
    for(let i=0;i<6;i++){
      const age=(clock*.187+i/6)%1
      const drift=air.over(age*4.179)
      const r=width*(.236+.271*age)
      const x=point.x+width*age*(.142*clamp(drift.x,-4,4)+.097*Math.sin(16*age+i))
      const z=point.z+width*age*(.142*clamp(drift.z,-4,4)+.11*Math.cos(11*age+i))
      const weight=smooth(.0,.18,age)*(1-smooth(.537,.925,age))*(1-smooth(.78,1.189,t))
      medium.lobe(x,point.y+age*width*1.86,z,r,r*1.483,r,weight*.593,.0,0,1)
    }
    medium.illuminate()
    billows.write(0,origin.x+size.x*.5,origin.y,origin.z+size.z*.5,size.x,size.y,size.z,0,1)
    billows.commit(1)
    billows.update(seconds,state.power,0,0,mode)
    for(let i=0;i<capacity;i++){
      const k=i*5,a=attrs[k],b=attrs[k+1],c=attrs[k+2],d=attrs[k+3],e=attrs[k+4]
      const column=i<capacity*.28
      const contact=i>=capacity*.61
      const rate=column?.061+.111*b:contact?.239+.244*b:.116+.128*b
      const phase=(a+seconds*rate)%1
      const age=phase/rate
      const drift=air.over(age)
      const reach=column?0:Math.max(0,travel-track.length*d*(contact?.41:.87))
      track.at(reach,point)
      heading(reach)
      const elevation=(contact?.107:column?2.54:1.034)*width*phase
      const scale=width*(contact?.181+phase*.246+.097*c:(column?.334:.178)+.363*phase+.178*c)
      const lateral=(b-.5)*width*(contact?.963+phase*1.336:.46+phase*.91)
      const along=(c-.5)*scale+(contact?(phase-.091)*.438*width:0)
      const driftScale=(contact?.151:column?.824:.674)*age
      const x=point.x+tz*lateral+tx*along+drift.x*driftScale
      const z=point.z-tx*lateral+tz*along+drift.z*driftScale
      const y=(ground&&!column?ground(x,z):point.y)+elevation+(contact?.169:.18)*scale
      const density=dust*(column?.403:contact?.581:.183)*smooth(.0,.13,phase)*(1-smooth(.4,.96,phase))*clamp(state.power)/tier.particles
      const light=(contact?.041:.059)+phase*(contact?.093:.178)+.039*e
      cloud.put(x,y,z,x,y,z,scale,scale*(contact?.558:.87+.37*d),light,light*.891,light*.853,density,phase,e*18)
    }
    cloud.commit(mode)
    return state
  }
  function reset(){
    clock=0;state.time=0;state.lit=true;stopped=-Infinity
    return update(0)
  }
  function dispose() {
    if(disposed)return
    disposed=true;billows.dispose();medium.dispose();cloud.dispose();object.removeFromParent()
  }
  update(0)
  return {object,state,preset:'ash',set,update,reset,dispose,
    shadowAt(x,y,z){return state.power>0?clamp(state.power)*medium.shadowAt(x,y,z):0},
    ignite(){if(clock>=duration)clock=0;state.lit=true;stopped=-Infinity},
    extinguish(){if(state.lit)stopped=state.time;state.lit=false},
    get needsFrame(){return !disposed&&(state.power>.0001||state.lit&&intensity>0&&clock<duration)}}
}
