import { Group, PointLight } from 'three'
import { clamp, choice, gust, number, random, smooth, TAU, vector, windHistory } from './math.js'
import { firePresets, palettes, qualities } from './presets.js'
import { jetSupply } from './combustion.js'
import { makeVolume } from './volume.js'
import { createParticles } from './particles.js'

export { firePresets, palettes, qualities }
export const fireDebug = Object.freeze({ final:0, density:1, heat:2, flow:3, sheet:4, slices:5, particles:6 })
const sparkColor = 0xffc267
const valid = (value, key, min, max) => number(value, key, min, max)
const indexSeed = seed => random(seed)() * 37

function defaultPorts(preset) {
  if (preset === 'gas') return Array.from({length:28}, (_,i) => {
    const a = i*TAU/28, x = Math.cos(a), z = Math.sin(a)
    return { position:[x*.042,0,z*.042], tilt:[x*.564,z*.564], gain:.97+.047*Math.sin(5.638*i) }
  })
  if (preset === 'wall') return Array.from({length:9}, (_,i) => ({
    position:[(i-4)*.79,0,Math.sin(i*3.1)*.07], height:2.55+.33*Math.sin(i*2.7)
  }))
  return [{}]
}

function writePort(out, input, preset, i, seed) {
  const pos = vector(input.position ?? [0,0,0],3,'position')
  const tilt = vector(input.tilt ?? [0,0],2,'tilt')
  out.x = pos[0]; out.y = pos[1]; out.z = pos[2]
  out.tiltX = tilt[0]; out.tiltZ = tilt[1]
  out.width = valid(input.width ?? preset.width,'width',1e-5,1e5)
  out.height = valid(input.height ?? preset.height,'height',1e-5,1e5)
  out.depth = valid(input.depth ?? preset.depth ?? out.width,'depth',1e-5,1e5)
  out.gain = valid(input.gain ?? 1,'gain',0,2)
  out.phase = valid(input.phase ?? indexSeed(seed + i*173),'phase')
  return out
}

/**
 * A bank of fire ports, optional dynamic light and fixed particle pools.
 * All coordinates are local to object, in metres. Call update with absolute
 * seconds from the host. There is deliberately no clock or renderer here.
 */
export async function createFire({
  renderer, preset='campfire', quality='balanced', seed=6138, ports=defaultPorts(preset),
  capacity=ports.length, light=true, wind=[0,0], intensity=1, palette, smoke, sparks=1,
  debug='final', width, height, depth, pressure, groundY, particles:includeParticles=true,initialBurst=true,coldStart=false,repeat=false,
  sparkPattern='flare',sceneDepth
}={}) {
  choice(preset,firePresets,'preset')
  choice(quality,qualities,'quality')
  valid(seed,'seed')
  if (!Number.isInteger(capacity) || capacity<1 || capacity>4096 || ports.length>capacity) throw new RangeError('Invalid port capacity')
  if(!['flare','scale','electrode'].includes(sparkPattern))throw new RangeError('Invalid sparkPattern')
  const electrode=preset==='spark'&&sparkPattern==='electrode'
  const profile = firePresets[preset], tier = qualities[quality]
  const rocket=['afterburner','methalox','vacuum','hall'].includes(preset)
  const chase=capacity>1&&(preset==='gas'||preset==='wall')
  const bornCold=!!coldStart&&!['spark','ember','arc'].includes(profile.kind)
  const ignition=bornCold?0:-Infinity
  const shape = { ...profile, width:width ?? profile.width, height:height ?? profile.height, depth }
  if(groundY!=null){
    valid(groundY,'groundY')
    if(!rocket||capacity!==1)throw new RangeError('groundY applies to a single exhaust port')
  }
  let ambient=preset==='vacuum'||preset==='hall'?0:1
  const object = new Group()
  object.name = 'FireyJS • ' + preset
  const state = { time:0,power:0,windX:0,windZ:0,draftX:0,draftZ:0,palette:null,fracture:null,burstAt:null,radiance:1,ash:0,soot:0,debug:0,lit:true }
  if(preset==='embers')state.center={x:0,y:.064,z:0}
  const banks = Array.from({length:capacity},()=>({}))
  const staged = Array.from({length:capacity},()=>({}))
  const active = []
  const lamp = light ? new PointLight(0xff8334,0,1,2) : null
  const firstBurst=initialBurst&&preset==='spark'?0:-Infinity
  let volume, particles, disposed=false, burstAt=firstBurst
  state.burstStrength=1
  let offAt = -Infinity, onAt = ignition, power = 1, hue = '', requestedSmoke = 0
  const wood=profile.kind==='wood',wick=profile.kind==='wick'
  const column=wood||wick?windHistory(true):null
  const flight=(wick?.173:.528)/profile.speed
  const jet=profile.kind==='jet',magic=profile.kind==='magic'
  const decay=profile.kind==='arc'?.106:wood?.532:preset==='lighter'?.109:wick?.238:profile.kind==='gas'?.145:.35
  const buildup=rocket?(preset==='afterburner'?.78:preset==='hall'?.774:preset==='vacuum'?.51:.48):
    profile.kind==='arc'?.048:wood?.69:wick?.215:profile.kind==='gas'?.131:.27
  const preheat=wood?.066:preset==='lighter'?.107:0
  let from=bornCold?0:1,cutPower=0,staggered=false
  function envelope(t){
    if(state.lit)return from+(1-from)*smooth(preheat,buildup,t-onAt)
    return from*(1-smooth(0,decay,t-offAt))
  }
  // A cut freezes the ignition front. Keep a little residual heat only
  // at ports the front had actually reached when the valve closed.
  const chaseAge=t=>Math.max(0,(state.lit?t:Math.min(t,offAt))-onAt)
  const reach=(p,age)=>p.residual+(1-p.residual)*smooth(0,preset==='gas'?.08:.228,age-p.delay)
  let lightSize=0, lightGain=0

  function set(options={}) {
    const next = choice(options.palette ?? (hue || profile.palette),palettes,'palette')
    const color = palettes[next]
    const velocity = options.wind
    if (velocity !== undefined) vector(velocity,2,'wind')
    const nextPressure=valid(options.pressure??ambient,'pressure',0,1)
    const scale = valid(options.intensity ?? power,'intensity',0,2)
    const soot = valid(options.smoke ?? requestedSmoke,'smoke',0,2)
    const ash = valid(options.sparks ?? state.ash,'sparks',0,2)
    const mode = options.debug === undefined ? state.debug : fireDebug[choice(options.debug,fireDebug,'debug')]
    if (velocity) {
      const strength = rocket?0 : preset==='stove'?.009 : preset==='lamp'?.031 : profile.kind==='gas'?.035 : profile.kind==='wick'?.12 : .085
      state.windX = clamp(velocity[0]*strength,-1.1,1.1)
      state.windZ = clamp(velocity[1]*strength,-1.1,1.1)
    }
    ambient=nextPressure
    power = scale
    state.ash = ash
    state.soot = requestedSmoke = soot
    state.debug = mode
    if (hue !== next) {
      state.palette = color
      hue = next
      volume?.tint(color)
      lamp?.color.set(electrode?0x9caaff:preset==='spark'?sparkColor:color.light)
    }
    return object
  }
  function setPorts(values) {
    if (!Array.isArray(values) || values.length > capacity) throw new RangeError('Port capacity exceeded')
    for (let i=0; i<values.length; i++) writePort(staged[i],values[i],shape,i,seed)
    active.length = values.length
    lightSize = 0
    lightGain = 0
    for (let i=0; i<values.length; i++) {
      const p = active[i] = Object.assign(banks[i],staged[i])
      // Travel both ways from the white ceramic igniter. The slot on
      // the far side catches last. The wall lights from its centre.
      if(chase){
        p.residual??=0
        p.delay=preset==='gas'?
          Math.acos(clamp((-.591*p.x+.8066*p.z)/Math.max(.0001,Math.hypot(p.x,p.z)),-1,1))*.082:
          Math.abs(2*i+1-values.length)/values.length*.39
      }
      volume?.write(i,p.x,p.y,p.z,p.width,p.height,p.depth,p.phase,p.gain,p.tiltX,p.tiltZ)
      if (lamp && p.gain*p.height > lightGain) {
        lightGain = p.gain*p.height
        lightSize = p.height
        lamp.position.set(p.x+p.tiltX*p.height*.27,p.y+p.height*.28,p.z+p.tiltZ*p.height*.27)
        lamp.distance = p.height * (profile.kind==='wick'?20:5.8)
      }
    }
    if(lamp&&active.length===1&&['campfire','barrel','stove','brazier'].includes(preset)){
      lamp.position.y=active[0].y+active[0].height*.405
    }
    if(lamp&&(preset==='wall'||preset==='gas')&&active.length>1)centreLamp()
    volume?.commit(active.length)
  }
  // A row or ring of ports shares one light above its middle. The offsets
  // keep their proportion to the flames of the stock wall and burner.
  function centreLamp() {
    const n=active.length
    let x=0,y=0,z=0,tall=0,wide=0,radius=0
    for(let i=0;i<n;i++){
      const p=active[i]
      x+=p.x;y+=p.y;z+=p.z;tall+=p.height;wide+=p.width
    }
    x/=n;y/=n;z/=n
    if(preset==='wall'){lamp.position.set(x,y+tall/n*.261,z);return}
    for(let i=0;i<n;i++)radius=Math.max(radius,Math.hypot(active[i].x-x,active[i].y-y,active[i].z-z))
    lamp.position.set(x,y+tall/n*.933,z)
    lamp.distance=(radius+wide/n*.5)*5.92
  }
  function update(seconds) {
    if (disposed) return state
    const t = state.time = valid(seconds,'time',0)
    const burst = t-burstAt
    state.burstAt=preset==='spark'&&burst>=0&&Number.isFinite(burstAt)?burstAt:null
    // A spark has no fuel envelope. It flashes at the moment of contact.
    const flash=state.burstAt==null?0:state.burstStrength*(electrode?
      .93*Math.exp(-burst*15)+.346*Math.exp(-((burst-.104)**2)/.000421):
      Math.exp(-burst*(sparkPattern==='scale'?18:8)))
    const energy = power * (preset==='spark' ? flash : envelope(t))
    state.power = energy
    if(jet){
      const step=preset==='dragon'?.281:.179
      const a=repeat?jetSupply(preset,t):1
      const b=repeat?jetSupply(preset,t-step):1
      const c=repeat?jetSupply(preset,t-2*step):1
      const d=repeat?jetSupply(preset,t-3*step):1
      // Only the supply at the mouth reacts immediately. Light in flight
      // persists after closure and smoke uses its own longer transit time.
      state.valve=energy*a
      state.supply=repeat?energy:null
      state.power=energy*(.413*a+.327*b+.183*c+.077*d)
      volume.feed(a,b,c,d)
    }
    // Ignition travels up from the supply. Cutting the fuel releases the
    // last tongue instead of scaling a full-height texture to black.
    const since=t-offAt,relit=t-onAt
    state.cutAge=!state.lit?Math.max(0,since):null
    state.ignitionAge=state.lit&&Number.isFinite(relit)?relit:null
    let pressure=1
    if(chase)state.frontAge=Math.min(1,chaseAge(t))
    if(chase&&volume&&active.length&&(staggered||state.frontAge<.851)){
      pressure=0
      const ring=preset==='gas'
      for(let i=0;i<active.length;i++){
        const p=active[i]
        const local=state.frontAge-p.delay
        const port=reach(p,state.frontAge)
        const puff=ring?.27*smooth(0,.07,local)*(1-smooth(.067,.18,local)):0
        volume.gain(i,p.gain*(port+puff*(1-p.residual)))
        pressure+=port
      }
      pressure/=active.length
      staggered=state.frontAge<.851
    }
    const base=state.lit?-1:smooth(0,decay,since)*(wood?.67:.47)-.13
    const tip=state.lit&&relit<buildup?.058+1.12*(from+(1-from)*smooth(wood?preheat:0,buildup,relit)):2
    const style=profile.kind==='wick'?(preset==='match'?1.36:preset==='lighter'?.77:preset==='lamp'?.21:.35):
      profile.kind==='jet'?(preset==='dragon'?1:0):ambient
    const flow=wood||wick?gust(t,wick?.121:.328,seed*.017):1
    state.draftX=state.windX*flow
    state.draftZ=state.windZ*flow
    let tiltX=state.draftX,tiltZ=state.draftZ
    if(column){
      // Tilt the enclosing volume with the older gas. A second reading
      // near the root bends the sheet inside this frame as a gust passes.
      column.begin(state.instantWind?0:t,state.windX,state.windZ)
      const upper=column.over(flight)
      const drift=gust(t,flight,seed*.017)
      tiltX=upper.x*drift;tiltZ=upper.z*drift
      const root=column.over(flight*.218)
      const start=gust(t,flight*.218,seed*.017)
      volume.bend(start*root.x-tiltX,start*root.z-tiltZ)
    }
    state.aloftX=tiltX;state.aloftZ=tiltZ
    state.radiance=volume?.update(t*profile.speed,state.power>0?energy:0,tiltX,tiltZ,state.debug,style,hue===profile.palette,base,tip)??1
    if(wick){
      // A low-frequency intake changes the light, the diameter and
      // the tip together. The lamp's chimney attenuates this response.
      const clock=t*profile.speed+seed*.013
      const breath=.57*Math.sin(5.41*clock+.83*Math.sin(2.07*clock))+
        .32*Math.sin(11.57*clock+.47)+.126*Math.cos(21.3*clock)
      const intake=breath*(.291+.523*style)
      const flare=from===1||!state.lit?0:(1-from)*smooth(.032,.16,relit)*(1-smooth(.22,.91,relit))
      volume.wick(flare,intake)
      state.radiance=1+intake*.142+flare*(preset==='match'?1.17:.16)
    }
    state.radiance*=pressure
    if(magic){
      const clock=t*profile.speed
      state.radiance=.99+.157*Math.sin(clock*4.673+.783*Math.sin(1.389*clock))
    }
    if(jet){
      const clock=t*profile.speed+seed*.016
      state.radiance=.979+.087*Math.sin(7.31*clock+.53*Math.sin(4.316*clock))+.062*Math.cos(12.74*clock)
    }
    if(rocket){
      // Chamber pressure travels through the shear layer. Igniting a
      // cold nozzle sends a single expansion downstream. The discharge
      // of an electric thruster has a separate, slower rise.
      const clock=t*profile.speed+seed*.016
      const high=preset==='methalox',electric=preset==='hall'
      const swell=Math.sin(clock*6.38+.71*Math.sin(1.412*clock))*.459+
        Math.sin(clock*15.353+.938*Math.sin(2.46*clock))*.317+Math.cos(22.116*clock)*.224
      const surge=state.lit?(1-from)*smooth(.08,buildup,relit)*(1-smooth(buildup,1.53*buildup,relit)):0
      state.radiance=1+swell*(high?.073:electric?.029:.057)+surge*(electric?.09:.26)
      state.linerHeat=state.lit?0:cutPower*smooth(.0,.36,since)*(1-smooth(.36,2.04,since))
      volume.chamber(swell,surge)
    }
    if(preset==='embers'){
      const surge=t*(1.12+.773*Math.hypot(state.draftX,state.draftZ))
      const wake=.617*surge-.977*Math.sin(surge)
      state.radiance=.92+.157*Math.sin(surge)+.118*Math.sin(wake)
      state.center.x=.128*Math.sin(surge-1.42)+.074*Math.sin(wake)
      state.center.y=.049+.023*state.radiance
      state.center.z=.137*Math.cos(wake)+.058*Math.cos(surge)
    }
    particles?.update(t,active,state,state.debug,burst,since,relit,cutPower)
    if (lamp) {
      const phase = t*profile.speed + seed*.001
      const wobble = Math.sin(phase*7)*.078+Math.sin(phase*13.4)*.052+Math.sin(phase*23.1)*.041
      const pulse = profile.kind==='arc' ? .48+.52*Math.abs(Math.sin(t*37)) : wood||wick||rocket||jet||magic||preset==='embers'?state.radiance:pressure*(1+wobble*(profile.kind==='gas'?.1:1))
      // Three limits inverse-square amplification near the origin. Preserve
      // the footprint of centimetre-scale sources within that near field.
      const near = electrode ? .091 : profile.kind==='wick' ? .062 : profile.kind==='arc' ? .021 : profile.kind==='gas'?.035:.008
      lamp.intensity = profile.light * Math.max(near,lightSize*lightSize) *
        (lightGain / Math.max(1e-6,lightSize)) * state.power * pulse
    }
    return state
  }
  function ignite(time=state.time) {
    valid(time,'time',0)
    const residual=envelope(time)
    if(chase)for(const p of active)p.residual=residual*reach(p,chaseAge(time))
    from=residual
    onAt=time; state.lit=true
    if(initialBurst){burstAt=onAt;state.burstStrength=1}
  }
  function extinguish(time=state.time) {
    if (!state.lit) return
    valid(time,'time',0)
    from=envelope(time)
    cutPower=from*power
    offAt=time; state.lit=false; burstAt=-Infinity
  }
  function reset() {
    state.burstStrength=1
    if(chase)for(const p of banks)p.residual=0
    offAt=-Infinity; onAt=ignition; cutPower=0; burstAt=firstBurst; state.lit=true; from=bornCold?0:1
    return update(0)
  }
  function dispose() {
    if (disposed) return
    disposed=true
    volume?.dispose(); particles?.dispose(); lamp?.dispose()
    lamp?.removeFromParent()
    object.removeFromParent()
  }
  set({wind,intensity,palette,smoke:smoke??profile.smoke,sparks,debug,pressure})
  setPorts(ports)
  try {
    if (!['spark','ember'].includes(profile.kind)) {
      const count = capacity > 12 && profile.kind!=='gas' ? Math.max(12, Math.round(tier.slices*.69)) : tier.slices
      const kind=preset==='city'||preset==='forest'?'front':profile.kind
      volume = await makeVolume({renderer,kind,capacity,count,preset,seed,groundY,sceneDepth})
      if(volume.center)state.center=volume.center
      volume.tint(state.palette)
      object.add(volume.mesh)
      setPorts(ports)
    }
    if(includeParticles){
      particles = await createParticles({renderer,seed,profile,tier,preset,sparkPattern})
      if (particles.sparks) object.add(particles.sparks.mesh)
      if (particles.vapor) object.add(particles.vapor.mesh)
    }
    if (lamp) object.add(lamp)
    update(0)
  } catch(e) { dispose(); throw e }
  return {
    object, light:lamp, profile, preset, quality, state, capacity, setPorts, set, update, ignite, extinguish, reset,
    burst(time=state.time,strength=1) {
      valid(time,'time',0)
      state.burstStrength=valid(strength,'strength',0,1)
      burstAt=time
    },
    get portCount() { return active.length },
    get needsFrame() { return !disposed && active.length>0 && (state.lit && power>0 && (preset!=='spark'||state.time-burstAt<1) || state.time-offAt<2.1) },
    dispose
  }
}
