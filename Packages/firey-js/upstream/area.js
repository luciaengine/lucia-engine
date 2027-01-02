import { Group, PointLight } from 'three'
import { choice, clamp, number, random, smooth, vector, windHistory } from './math.js'
import { createFire, palettes, qualities } from './fire.js'
import { createFireFront } from './spread.js'
import { makeCloud } from './particles.js'

function terrain(value,x,z,index,defaultValue) {
  const result=value == null ? defaultValue : typeof value==='function'?value(x,z,index):value[index]
  return number(result,'cell height')
}

/**
 * Bind a terrain grid to a bounded bank of ports. A site may supply the
 * height of its canopy or roof independently of its ground elevation.
 * Pass autoStep:false to display a grid that a host already advances.
 */
export async function createFireArea({
  renderer, preset='forest', seed=6138, quality='balanced', front=createFireFront({seed}),
  elevation, flameHeight, wind=[1.6,.18], rain=0, rate=1, intensity=1, maxPorts=196, autoStep=true,
  sceneDepth, palette='flame', debug='final', smoke=1, sparks=1, lights=true
}={}) {
  choice(preset,{forest:1,city:1},'area preset')
  choice(quality,qualities,'quality')
  const {columns,rows,cellSize:h}=front
  if(!Number.isInteger(maxPorts)||maxPorts<1||maxPorts>4096)throw new RangeError('Invalid maxPorts')
  if(!Number.isInteger(columns)||!Number.isInteger(rows)||!front.heat||!front.fuel||!front.smoke||!front.char)throw new TypeError('Expected a fire front')
  vector(wind,2,'wind');number(rain,'rain',0,1);number(rate,'rate',0,12)
  number(intensity,'intensity',0,2);number(smoke,'smoke',0,2)
  const object=new Group()
  const capacity=Math.min(maxPorts,columns*rows)
  const fire=await createFire({renderer,preset,quality,seed,sceneDepth,ports:[],capacity,light:false,
    wind,palette,intensity,smoke:0,sparks,debug,particles:false})
  const weather={wind:[wind[0],wind[1]],rain}
  const area=new Float32Array(2*columns*rows)
  const portTable=[]
  const rnd=random(seed)
  const bank=Array.from({length:capacity},()=>({index:0,position:[0,0,0],tilt:[0,0],phase:0,width:1,height:1,gain:0}))
  const cells=new Int32Array(capacity)
  const winners=new Float32Array(capacity)
  const state={time:0,lit:true,power:0,active:0,glow:0,progress:0}
  const sootCount=capacity*(quality==='preview'?1:quality==='balanced'?2:3)
  const plume=new Float32Array(5*capacity),draft=windHistory(true)
  let cloud,motes
  try {
    for(let i=0;i<columns*rows;i++){
      const x=(i%columns+.5-columns/2)*h, z=(Math.floor(i/columns)+.5-rows/2)*h
      area[i*2]=terrain(elevation,x,z,i,front.elevation[i])
      area[i*2+1]=number(terrain(flameHeight,x,z,i,h*(preset==='forest'?3.42:2.16)),'flameHeight',.001,1e4)
    }
    cloud=await makeCloud({renderer,capacity:sootCount,soot:true})
    motes=await makeCloud({renderer,capacity:capacity+(front.embers?.capacity??0)})
  } catch(e){fire.dispose();cloud?.dispose();throw e}
  const flecks=Float32Array.from({length:5*sootCount},rnd)
  // Seed the same cell in each quality tier. The flames may lean across
  // their cell, but heat transport always uses the true cell centre.
  const vary=random(seed+397)
  const phases=Float32Array.from({length:columns*rows},()=>vary()*37)
  const offsets=Float32Array.from({length:columns*rows*4},()=>vary()-.5)
  const scatter=preset==='city'?.38:.63
  object.add(fire.object,cloud.mesh,motes.mesh)
  cloud.mesh.renderOrder=7
  motes.mesh.renderOrder=8
  const lamps=[]
  if(lights)for(let i=0;i<3;i++){
    const lamp=new PointLight(palettes[palette].light,0,h*4.25,2)
    object.add(lamp);lamps.push(lamp)
  }
  let disposed=false
  const zonesX=Math.min(columns,capacity,Math.max(1,Math.floor(Math.sqrt(capacity*columns/rows))))
  const zonesZ=Math.min(rows,Math.floor(capacity/zonesX))
  const zones=new Uint16Array(columns*rows)
  for(let i=0;i<zones.length;i++) {
    const x=i%columns,z=Math.floor(i/columns)
    zones[i]=capacity===zones.length?i:Math.floor(x*zonesX/columns)+zonesX*Math.floor(z*zonesZ/rows)
  }
  function set(changes) {
    const nextIntensity=number(changes.intensity??intensity,'intensity',0,2)
    const nextRain=number(changes.rain??weather.rain,'rain',0,1)
    const nextRate=number(changes.rate??rate,'rate',0,12)
    const nextSmoke=number(changes.smoke??smoke,'smoke',0,2)
    const nextWind=vector(changes.wind??weather.wind,2,'wind')
    fire.set({...changes,wind:nextWind,smoke:0})
    weather.wind[0]=nextWind[0];weather.wind[1]=nextWind[1]
    weather.rain=nextRain
    intensity=nextIntensity;rate=nextRate;smoke=nextSmoke
    if(changes.palette)for(const lamp of lamps)lamp.color.set(palettes[changes.palette].light)
  }
  function update(seconds){
    if(disposed)return state
    number(seconds,'time',0)
    if(seconds<state.time && autoStep)reset()
    const dt=(seconds-state.time)*rate
    if(autoStep && dt>0){
      if(!Number.isSafeInteger(Math.ceil(dt*60)))throw RangeError('Elapsed interval out of range')
      for(let remaining=dt;remaining>0;remaining-=120)front.step(Math.min(remaining,120),weather)
    }
    draft.begin(seconds,weather.wind[0],weather.wind[1])
    state.time=seconds
    const {heat,fuel,char}=front
    cells.fill(-1);winners.fill(0)
    let burnt=0,total=0
    for(let i=0;i<heat.length;i++){
      const available=smooth(.001,.17,fuel[i])
      const score=heat[i]*available
      const slot=zones[i]
      if(score>.101 && score>winners[slot]){winners[slot]=score;cells[slot]=i}
      burnt+=char[i];total+=char[i]+fuel[i]
    }
    let count=0,peak=0,powerSum=0,centreX=0,centreZ=0
    for(let j=0;j<cells.length;j++){
      const i=cells[j]
      if(i<0)continue
      const p=bank[count]
      const x=(i%columns+.5-columns/2)*h, z=(Math.floor(i/columns)+.5-rows/2)*h
      const f=smooth(.1,.91,winners[j])
      p.index=i
      // Neighbouring groups rise and settle together. A spent root
      // produces a smaller, cooler source before the smoke takes over.
      const wave=Math.sin((x+.48*z)*.53/h-seconds*1.44)+.79*Math.cos(z*.91/h+.61*seconds)
      const breath=.81+.148*wave+.147*Math.sin(phases[i]+seconds*1.64)
      const fresh=.489+.511*smooth(.07,.492,fuel[i])
      p.gain=.01+f*clamp(breath*fresh,.33,1.08)
      const k=i*4
      p.position[0]=x+h*scatter*offsets[k];p.position[1]=area[i*2];p.position[2]=z+h*scatter*offsets[k+1]
      p.height=area[i*2+1]*(.453+.606*f)*(1+.538*offsets[k+2])*(.641+.438*breath)*(.79+.21*fresh)
      p.width=h*(1.13+.571*f)*(1+.57*offsets[k+3])
      p.depth=h*(1.14+.609*f)*(1-.51*offsets[k+3])
      p.tilt[0]=offsets[k+1]*.268+.078*wave
      p.tilt[1]=offsets[k+2]*.173+.052*Math.sin((x+z)*.74/h-seconds*.79)
      p.phase=phases[i]
      portTable[count++]=p
      peak=Math.max(peak,f)
      powerSum+=p.gain
      centreX+=p.position[0]*p.gain
      centreZ+=p.position[2]*p.gain
    }
    portTable.length=count
    fire.setPorts(portTable)
    fire.update(seconds)
    // Pool sources by location, not by their order in the active set.
    // Adding a burning cell elsewhere must not make all highlights jump.
    for(let k=0;k<lamps.length;k++){
      const light=lamps[k]
      let x=0,y=0,z=0,mass=0
      for(let j=0;j<count;j++){
        const p=portTable[j]
        const target=p.position[0]/h/columns+.5
        const score=p.gain*p.gain*Math.exp(-32*(target-(k+.5)/lamps.length)**2)
        x+=p.position[0]*score
        y+=(p.position[1]+p.height*.29)*score
        z+=p.position[2]*score
        mass+=score
      }
      light.intensity=h*h*Math.min(1.59,mass)*intensity*(7+.52*Math.sin(5.2*seconds+k*4.7))
      if(mass>.00001)light.position.set(x/mass,y/mass,z/mass)
    }
    const emberGain=fire.state.ash*intensity
    const airborne=front.embers
    const color=fire.state.palette.core
    if(airborne&&emberGain>0){
      for(let i=0;i<airborne.count;i++){
        const from=airborne.fromRow[i]*columns+airborne.fromColumn[i]
        const to=airborne.toRow[i]*columns+airborne.toColumn[i]
        const t=airborne.progress[i]
        const dx=(airborne.toColumn[i]-airborne.fromColumn[i])*h,dz=(airborne.toRow[i]-airborne.fromRow[i])*h
        const x=(airborne.fromColumn[i]+.5-columns/2)*h+dx*t
        const z=(airborne.fromRow[i]+.5-rows/2)*h+dz*t
        const y0=area[2*from]+area[2*from+1]*.41,y1=area[2*to]+h*.19
        const apex=h*(1.12+airborne.heat[i]*1.3)
        const y=y0+(y1-y0)*t+4*apex*t*(1-t)
        const decay=.019/airborne.life[i]
        const r=airborne.size[i]*.307
        const alpha=emberGain*smooth(0,.1,t)*(.76+.24*Math.cos(23.1*t))
        motes.put(x,y,z,x-dx*decay,y-(y1-y0+4*apex*(1-2*t))*decay,z-dz*decay,r,r,
          color[0]*1.52,color[1]*(1-.64*t),color[2]*.49,alpha,t,phases[from])
      }
    }
    if(emberGain>0)for(let j=0;j<count;j++){
      const p=portTable[j]
      const a=phases[p.index]
      const age=(seconds*(.18+.077*Math.sin(a))+a)%1
      const lift=p.height*(.35+age*1.14)
      const tail=draft.over(age*2.39)
      const x=p.position[0]+Math.cos(a+age*3.1)*p.width*.16+tail.x*lift*.143
      const y=p.position[1]+lift
      const z=p.position[2]+Math.sin(a+age*2.7)*p.width*.18+tail.z*lift*.143
      const r=h*(.0083+.004*Math.cos(a*4.73))
      motes.put(x,y,z,x-.014*weather.wind[0],y-h*.045,z-.014*weather.wind[1],r,r,
        color[0],color[1]*(1-.76*age),color[2]*.41,emberGain*p.gain*Math.sin(age*Math.PI),age,a)
    }
    motes.commit(fire.state.debug)
    // A slowly dissipating plume remains when all combustible cells in
    // a block are gone. Its source is the transported smoke field.
    // Pool optical mass and first moments per geographical zone. A
    // saturating preview budget still covers both sides of the fire.
    // The positions move continuously even when a neighbour overtakes
    // the cell that was contributing the most smoke.
    plume.fill(0)
    for(let i=0;i<heat.length;i++){
      const m=front.smoke[i]
      if(m<.00015)continue
      const k=zones[i]*5
      plume[k]+=m
      plume[k+1]+=m*(i%columns+.5-columns/2)*h
      plume[k+2]+=m*area[2*i]
      plume[k+3]+=m*(Math.floor(i/columns)+.5-rows/2)*h
      plume[k+4]+=m*heat[i]
    }
    const attenuation=(quality==='preview'?1.36:quality==='balanced'?1:.71)/
      (1+.0052*Math.max(0,count-18)+.38*burnt/Math.max(1,total))
    const density=sootCount/capacity
    for(let i=0;i<capacity;i++){
      const m=i*5,mass=plume[m]
      if(mass<.002)continue
      const x=plume[m+1]/mass, y=plume[m+2]/mass, z=plume[m+3]/mass
      const source=plume[m+4]/mass
      const size=Math.min(1.46,1+.13*Math.log1p(5*mass))
      for(let j=0;j<density;j++){
        const k=(i*density+j)*5
        // Stagger the rising lobes. Never let a whole column disappear
        // when all its particles wrap to the base at the same time.
        const life=5.81+flecks[m+1]*3.83
        const elapsed=flecks[m]+seconds/life+j/density
        const cycle=Math.floor(elapsed),age=elapsed-cycle
        const lift=h*(.123+4.63*age+2.56*age*age)
        const air=draft.over(age*life)
        const curl=phases[i]+2.39996*cycle+age*4.86
        const roll=h*(.198+.559*age)
        const cx=x+(flecks[k+2]-.5)*h+air.x*lift*(.139+.139*age)+Math.cos(curl)*roll
        const cy=y+lift
        const cz=z+(flecks[k+3]-.5)*h+air.z*lift*(.139+.139*age)+Math.sin(curl)*roll
        const width=h*size*(.84+1.57*age)*(.84+flecks[k+4]*.42)
        const glow=source*Math.exp(-age*7.07)*intensity
        const alpha=smoke*attenuation*clamp(mass*6.2)*smooth(.017,.212,age)*(1-smooth(.53,1,age))*1.163
        const ash=.018+age*.068
        cloud.put(cx,cy,cz,cx,cy,cz,width,width*(1.09+.31*flecks[k+2]),
          ash+glow*color[0]*.217,ash*.95+glow*color[1]*.139,ash*1.16+glow*color[2]*.147,alpha,age,phases[i]+j)
      }
    }
    cloud.commit(fire.state.debug)
    state.active=count
    state.energy=powerSum*intensity
    state.centerX=powerSum?centreX/powerSum:0
    state.centerZ=powerSum?centreZ/powerSum:0
    state.power=peak*intensity
    state.glow=peak*intensity
    state.progress=burnt/Math.max(1e-6,total)
    return state
  }
  function reset(){
    if(autoStep)front.reset()
    state.time=0;state.lit=true;fire.reset()
    return update(0)
  }
  function ignite(x=0,z=0,radius=h*1.31,strength=1){
    const count=front.ignite(x,z,radius,strength)
    if(count)state.lit=true
    return count
  }
  function extinguish() {
    state.lit=false
    front.heat.fill(0)
    if(front.embers)front.embers.count=0
    if(front.stats)front.stats.active=front.stats.burning=front.stats.embers=0
  }
  function dispose() {
    if(disposed)return
    disposed=true;fire.dispose();cloud.dispose();motes.dispose();object.removeFromParent()
    for(const light of lamps)light.dispose()
  }
  update(0)
  return {object,fire,front,preset,state,set,update,reset,ignite,extinguish,
    quench:front.quench,dispose,get rain(){return weather.rain},get needsFrame(){
      return !disposed&&(state.active>0||!!front.embers?.count||front.smoke.some(n=>n>.002)||front.heat.some(n=>n>.002))
    }}
}
