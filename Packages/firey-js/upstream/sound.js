import {timbres as profiles, pole, resonance, synthesis, dice, crack, processorName} from './acoustics.js'

const TAU = Math.PI * 2
const DEFAULT_RATE = 48000
const VOICE_FADE = .085
const START_FADE = .045
const aliases = Object.freeze({ campfire: 'wood', candle: 'wick', wildfire: 'wild', welding: 'arc', smelting: 'smelt', 'pyroclastic-flow': 'pyroclastic' })

function finite(value, name) {
  if (!Number.isFinite(value)) throw new TypeError(`${name} must be a finite number`)
  return value
}

function clamp(value, low, high, name) {
  finite(value, name)
  return Math.max(low, Math.min(high, value))
}

function normaliseProfile(value) {
  if (typeof value !== 'string') throw new TypeError('profile must be a string')
  const name = value.toLowerCase()
  const profile = Object.hasOwn(aliases,name) ? aliases[name] : name
  if (!Object.hasOwn(profiles,profile)) throw new RangeError(`Unknown fire profile: ${value}`)
  return profile
}

const softLimit=x=>Math.max(-.94,Math.min(.94,x))
const response = level => level**.82*(.25+.75*level)
const engineRate = (profile, throttle) => 1 - profiles[profile].spool * .27 * (1 - throttle)

function makeLoop(left, right, rate, fadeSeconds) {
  const frames = left.length
  const fadeFrames = Math.min(Math.floor(frames / 4), Math.max(2, Math.round(fadeSeconds * rate)))
  if (fadeFrames < 2) return [left, right]
  const outLeft = new Float32Array(frames - fadeFrames)
  const outRight = new Float32Array(frames - fadeFrames)
  const middle = frames - fadeFrames * 2
  outLeft.set(left.subarray(fadeFrames, fadeFrames + middle))
  outRight.set(right.subarray(fadeFrames, fadeFrames + middle))
  const offset = middle
  const denom = fadeFrames - 1
  for (let i = 0; i < fadeFrames; ++i) {
    const t = i / denom
    const oldWeight = Math.cos(t * Math.PI * .5)
    const newWeight = Math.sin(t * Math.PI * .5)
    const tail = frames - fadeFrames + i
    outLeft[offset + i] = softLimit(left[tail] * oldWeight + left[i] * newWeight)
    outRight[offset + i] = softLimit(right[tail] * oldWeight + right[i] * newWeight)
  }
  return [outLeft, outRight]
}

function fadeEdges(left, right, rate) {
  const frames = Math.min(Math.floor(left.length / 2), Math.max(2, Math.round(rate * .012)))
  const denom = frames - 1
  for (let i = 0; i < frames; ++i) {
    const t = i / denom
    const up = t * t * (3 - 2 * t)
    const down = 1 - up
    left[i] *= up
    right[i] *= up
    left[left.length - frames + i] *= down
    right[right.length - frames + i] *= down
  }
  left[0] = right[0] = 0
  left[left.length - 1] = right[right.length - 1] = 0
  return [left, right]
}

/**
 * Render a deterministic, stereo fire bed without AudioContext or browser globals.
 * Set loop:true for a buffer whose ends are crossfaded for seamless looping.
 * Optional bursts [{time,strength,pan,cue}] place a contact on the sample clock.
 */
export function renderFireSound({
  profile = 'wood', seed = 1, duration = 8, sampleRate = DEFAULT_RATE,
  intensity = .62, wind = 0, distance = 0, pan = 0, gain = 1,
  loop = false, loopFade = .08, bursts = []
} = {}) {
  profile = normaliseProfile(profile)
  if (!Number.isInteger(seed)) throw new TypeError('seed must be an integer')
  if (!Number.isInteger(sampleRate) || sampleRate < 8000 || sampleRate > 192000) {
    throw new RangeError('sampleRate must be an integer from 8000 to 192000')
  }
  finite(duration, 'duration')
  if (duration <= 0) throw new RangeError('duration must be greater than zero')
  intensity = clamp(intensity, 0, 1, 'intensity')
  wind = clamp(wind, 0, 1, 'wind')
  distance = clamp(distance, 0, 100000, 'distance')
  pan = clamp(pan, -1, 1, 'pan')
  gain = clamp(gain, 0, 1, 'gain')
  loopFade = clamp(loopFade, .001, 2, 'loopFade')

  if (!Array.isArray(bursts)) throw new TypeError('Expected an array of bursts')
  const count = Math.ceil(duration * sampleRate)
  if (!Number.isSafeInteger(count) || count < 1) throw new RangeError('duration is too large to render')
  const left = new Float32Array(count)
  const right = new Float32Array(count)
  if ((!intensity && !bursts.length) || !gain) return loop ? makeLoop(left, right, sampleRate, loopFade) : [left, right]
  const intensityLevel=response(intensity)
  const reach=intensityLevel*gain/(1+distance*.018)
  const l=Math.sqrt(1-pan)*reach,r=Math.sqrt(1+pan)*reach
  const filter=pole(15200/(1+distance*.098),sampleRate)
  const generate=synthesis(profile,seed,sampleRate,intensity,wind)
  generate(left,right,intensity,wind)
  let a=0,b=0
  for(let i=0;i<count;i++){
    a+=filter*(left[i]-a);b+=filter*(right[i]-b)
    left[i]=.94*Math.tanh(a*l*.95)
    right[i]=.94*Math.tanh(b*r*.95)
  }
  for(const [i,hit] of bursts.entries()){
    const start=Math.round(finite(hit.time,'time')*sampleRate)
    if(start<0||start>=count)throw new RangeError('Burst time outside render interval')
    const strength=clamp(hit.strength??1,0,1,'strength')
    const location=clamp(hit.pan??pan,-1,1,'burst pan')
    const cue=hit.cue??'impact'
    const level=cue==='impact'?intensityLevel:1
    const [l,r]=makeBurst(profile,seed+7919*(i+1),sampleRate,strength*gain*level,location,distance,cue,strength)
    for(let j=0;j<l.length&&start+j<count;j++){
      left[start+j]=Math.max(-.94,Math.min(.94,left[start+j]+l[j]))
      right[start+j]=Math.max(-.94,Math.min(.94,right[start+j]+r[j]))
    }
  }

  return loop ? makeLoop(left, right, sampleRate, loopFade) : fadeEdges(left, right, sampleRate)
}

// A steel-on-steel contact first excites the support, then the short
// upper partials and a small set of slowly beating, longer lived modes.
function anvil(rng,rate,L,R,force){
  // The support keeps its pitch. The hot bar damps different partials
  // as the point and the force of the blow change. On a check stroke
  // the head lifts earlier, releasing the upper modes of the plate.
  const pitch=.994+.012*rng()
  const tap=1-force,spot=.19+.59*rng()
  const contact=.553+.364*rng()+.584*tap,bodyScale=.456+.509*force+.197*rng()
  const bank=[
    [102,.014,.39],[238,.02,.287],[446,.018,.146],[747,.034,.116],[919,.047,.067],
    [1166,.159,.079],[1179,.141,.04],[1416,.051,.056],[1801,.071,.078],[2165,.079,.057],
    [2458,.233,.061],[2467,.201,.058],[3063,.155,.066],[3854,.025,.121],[3997,.031,.081],
    [4748,.047,.078],[4862,.074,.051],[5330,.035,.109],[6596,.029,.045],[7433,.014,.048]
  ]
  for(const [hz,decay,gain] of bank){
    if(hz>rate*.44)continue
    const a=TAU*hz*pitch/rate,r=Math.exp(-1/(rate*decay*(hz>800?contact:bodyScale)))
    const b=2*r*Math.cos(a),c=-r*r
    const pan=rng()*.39-.195
    const excite=Math.abs(Math.sin(.517+spot*(hz**.526)*.469))
    const weight=hz<550?1.12*bodyScale:hz<1800?.94*contact:contact*(.79+.41*tap)
    const amplitude=gain*(.48+rng()*.68)*weight*(.261+1.089*excite)
    // The face of the hammer damps the ringing while it is in
    // contact. The bar is already moving by the time the head lifts.
    const start=Math.floor(rate*(hz<800?.00033*rng():.00014+.00103*rng()))
    let y=Math.sin(a)*amplitude,x=0
    for(let i=start;i<L.length;i++){
      L[i]+=y*(1-pan);R[i]+=y*(1+pan)
      const next=y*b+x*c
      x=y;y=next
    }
  }
  const post=resonance(176,143,rate),edge=resonance(2683,912,rate)
  const f=pole(7510,rate),b=pole(1296+390*tap,rate)
  const reboundAt=.013+.009*force+.009*rng()
  const nearL=Math.round(rate*.0091),nearR=Math.round(rate*.0143)
  const farR=Math.round(rate*.0327),farL=Math.round(rate*.0427)
  let fast=0,body=0,wallL=0,wallR=0
  for(let i=0;i<L.length;i++){
    const t=i/rate,n=rng()*2-1
    fast+=f*(n-fast)
    body+=b*(fast-body)
    const rebound=.36*Math.exp(-Math.abs(t-reboundAt)*432)+.11*Math.exp(-Math.abs(t-reboundAt*2.39)*163)
    const shock=.731*post(n)*Math.exp(-t*62)+.961*body*Math.exp(-t*79)
    const impact=(.883*(fast-body)+.528*edge(n))*(1.05*Math.exp(-t*159)+rebound)
    const l=i>=nearL?L[i-nearL]:0,r=i>=nearR?R[i-nearR]:0
    wallL+=.49*((i>=farL?L[i-farL]:0)-wallL)
    wallR+=.38*((i>=farR?R[i-farR]:0)-wallR)
    const tail=Math.min(1,(L.length-1-i)/(.046*rate))
    L[i]=(L[i]+shock+impact+.196*r-.121*l+.329*wallR-.154*wallL)*tail
    R[i]=(R[i]+shock+impact+.169*l-.106*r+.27*wallL+.133*wallR)*tail
  }
}

// Mechanical contact is independent of the fuel valve. An unlit source
// can click, strike or exhale even when the continuous bed is at zero.
// A falling span has one broad contact and a succession of much smaller
// impacts. Tile fragments ring in the street. Branches break against one
// another and are rapidly damped by the forest floor.
function collapse(profile,rng,rate,left,right,seed){
  const city=profile==='city'
  const floor=resonance((city?62:86)+21*rng(),city?53:76,rate)
  const body=resonance((city?154:217)+67*rng(),169,rate)
  const wash=resonance(city?541:613,city?779:1046,rate)
  const scrape=resonance(city?1866:2264,2519,rate)
  const dl=Math.round(rate*(city?.043:.079)),dr=Math.round(rate*(city?.073:.094))
  let a=0,b=0
  crack('wood',seed,rate,left,right,city?.31:.67)
  const count=city?44:23
  for(let j=0;j<count;j++){
    const t=.015+(city?.794:.593)*rng()**1.43
    const ix=Math.round(t*rate)
    const hz=(city?1927:1187)+(city?2866:2011)*rng()
    const scale=(city?1.12:.84)*(.335+.86*rng())/(1+2.31*t)
    const head=resonance(hz,(city?161:237)+hz*.089,rate)
    const roll=resonance(hz*.727,city?388:481,rate)
    const side=.54*(rng()-.5)
    let env=1,last=0
    const decay=Math.exp(-(city?246:341)*(1+.63*rng())/rate)
    for(let i=ix;i<Math.min(left.length,ix+rate*.036);i++){
      const n=(rng()*2-1)*env
      const x=scale*(.129*head(n)+.089*roll(n)+.144*(n-last))
      last=n
      left[i]+=(1-side)*x;right[i]+=(1+side)*x
      env*=decay
    }
  }
  const scatter=.139+.168*rng()
  const swing=city?.32+.295*rng():.267+.223*rng()
  const attack=1-pole(city?4.8:5.7,rate)
  const fall=1-pole(city?1.66:2.44,rate)
  const blur=pole(city?3612:2984,rate)
  let force=0,air=0,dust=0,l=0,r=0
  for(let i=0;i<left.length;i++){
    const n=rng()*2-1,h=rng()*2-1
    if(i===0)force=1
    else if(i===Math.floor(rate*scatter))force=city?.69:.29
    else if(i===Math.floor(rate*swing))force=city?.41:.163
    force*=fall
    dust+=.4*(1-attack)*(force-dust)
    air+=(1-attack)*(force-air)
    const thud=(.274*floor(n)+.159*body(h))*air
    const grit=dust*(.173*wash(h)+.127*scrape(n))
    a+=.37*((i>=dl?right[i-dl]:0)-a)
    b+=.312*((i>=dr?left[i-dr]:0)-b)
    l+=blur*(left[i]-l);r+=blur*(right[i]-r)
    left[i]=l*.819+thud+grit+a*(city?.274:.184)
    right[i]=r*.819+thud+grit*(1+.631*h)+b*(city?.245:.176)
  }
}

const cues=Object.freeze({impact:0,collapse:1.04,spark:.139,match:.73,flint:.36,valve:.48,latch:.24,breath:.55,quench:1.21,catch:.74})
function actionSound(cue,rng,rate,L,R,profile){
  const mechanical=cue==='flint'||cue==='valve'||cue==='latch'
  const scrape=cue==='match',steam=cue==='quench'
  const gust=cue==='breath',catching=cue==='catch'
  const pitch=.88+.22*rng()
  const pulse=(time,hz,seconds,gain,side)=>{
    if(hz*pitch>rate*.44)return
    const a=TAU*pitch*hz/rate,q=Math.exp(-1/(seconds*rate))
    const b=2*q*Math.cos(a),c=-q*q
    let x=0,y=gain*Math.sin(a)
    const end=Math.min(L.length,(time+seconds*7.7)*rate)
    for(let i=Math.round(time*rate);i<end;i++){
      L[i]+=y*(1-side);R[i]+=y*(1+side)
      const next=y*b+x*c
      x=y;y=next
    }
  }
  if(mechanical){
    const small=cue==='flint'
    const lid=profile==='lighter'
    const valve=cue==='valve'
    const release=profile==='blast'?.074:lid?.11:.045
    // A hard contact is mostly broad-band attack. Only the casing is
    // allowed to ring. Stagger its partials and let the pawl spring back.
    const impact=(at,gain,scale)=>{
      const elastic=[ [454,.0036,.047],[1238,.003,.073],[2149,.0073,.084],[3582,.0052,.112],
        [3823,.006,.054],[6031,.0036,.073],[6891,.024,.021] ]
      for(const [hz,s,g] of elastic){
        const decay=s*(lid?1.22:.73)*(.81+.47*rng())
        pulse(at+.00041*rng(),hz*scale,decay,g*gain*(.66+.77*rng()),.44*rng()-.22)
      }
      const begin=Math.floor(at*rate),length=Math.round(.031*rate),pan=.33*rng()-.165
      const fast=pole(7728,rate),slow=pole(1283,rate)
      let h=0,l=0
      for(let j=0;j<length&&begin+j<L.length;j++){
        const n=rng()*2-1,t=j/rate
        h+=fast*(n-h);l+=slow*(h-l)
        const a=gain*(.443*(h-l)+.212*l)*Math.exp(-423*t)
        L[begin+j]+=a*(1-pan);R[begin+j]+=a*(1+pan)
      }
    }
    if(small){
      impact(.008,.44,1.14)
      for(let k=0;k<11;k++){
        const u=k/10
        const time=.068+.081*(1-(1-u)**1.37)
        pulse(time,3313+713*rng(),.0012+rng()*.0012,.022+.069*rng(),u*.39-.27)
        pulse(time,1837,.0017,.027,-u*.21)
      }
      impact(.1,.77,1.033)
      impact(.156,.43,.936)
    }else if(lid){
      impact(.007,.163,1.13)
      impact(release,.91,1)
      impact(release+.0089,.39,1.08)
      impact(release+.03,.146,1.29)
    }else{
      const k=profile==='blast'?.59:.898
      impact(.005,valve?.624:.743,k)
      impact(.014+.007*rng(),.31,k*1.12)
      impact(release,valve?.84:.431,k*1.19)
      if(valve&&profile==='gas')impact(.072,.461,1.31)
    }
  }else if(scrape){
    // A small, dry contact in the box first. The moving head chatters
    // across the striker, then the coating lights and hisses away.
    for(const [freq,amount] of [[364,.041],[1191,.037],[2217,.029],[3991,.022]])pulse(.007,freq,.0072,amount,-.17)
    for(let i=0;i<29;i++){
      const u=(i+rng())/29
      const t=.008+.101*(1-(1-u)**1.39)
      pulse(t,711+2611*rng(),.0017+.001*rng(),.041*rng()*(1-.261*u),.47*u-.27)
    }
  }
  // Brief vapour pockets break through a bed of steam. Varying the
  // strike time, cavity size and decay keeps this far from a white-noise ramp.
  if(steam||scrape)for(let k=0;k<(steam?186:58);k++){
    const t=steam?.021+1.1*rng()**1.6:.097+.39*rng()**1.63
    const f=(steam?712:1100)+rng()**1.72*(steam?5017:5950)
    pulse(t,f,.00059+.0021*rng(),(.009+.114*rng()**3)*(steam?.586:.643)*Math.exp(-t*(steam?2.031:6.19)),rng()-.5)
  }
  const fibre=resonance(1236*pitch,957,rate),board=resonance(381*pitch,219,rate)
  const jet=resonance(catching?112:264,201,rate)
  const lp=pole(gust?256:catching?198:steam?396:682,rate),mid=pole(gust?1046:steam?1268:1798,rate)
  const hp=pole(gust?4457:steam?7311:9281,rate),rough=pole(71,rate)
  const phase=rate*(.005+rng()*.003)
  const friction=scrape?.109+.026*rng():0
  let bottom=0,body=0,top=0,pressure=0,rasp=0,grit=0,exhale=0,spray=0,fizz=0
  for(let i=0;i<L.length;i++){
    const t=i/rate,n=rng()*2-1
    bottom+=lp*(n-bottom)
    body+=mid*(n-body)
    top+=hp*(n-top)
    pressure+=rough*(n-pressure)
    const bright=top-body,grain=body-bottom
    let signal=0
    if(scrape||cue==='flint'){
      // An accelerating train of contacts excites a rasp followed by
      // the slower flare of the head, or the click of the pawl.
      const duration=scrape?friction:.113
      const u=Math.max(0,Math.min(1,(t-(scrape?.017:.061))/duration))
      if(--rasp<=0){
        grit=.17+.83*rng()
        rasp=phase*(.21+rng()*.81)*(1-.66*u)
      }
      grit*=Math.exp(-1/(.00052*rate))
      const swipe=Math.sin(Math.PI*u)**.58
      const grind=swipe*(.119+grit+Math.abs(pressure)*2.21)
      const gritTone=.19*fibre(n*grind)+.206*board(n*grind)+grind*(bright*(.11+.32*u)+grain*.41)
      const a=Math.max(0,t-duration*(scrape?1.013:.85)-(scrape?0:.061))
      const flare=(1-Math.exp(-a/.018))*Math.exp(-a/(scrape?.157:.057))
      if(scrape){
        const pressureRise=(1-Math.exp(-a/.027))*Math.exp(-a/.163)
        const rush=(.124*jet(n)+.116*bottom+.067*grain+.021*fibre(n))*flare
        const fireHiss=(.081+.146*grit)*bright*pressureRise
        signal=gritTone*(.411-.187*u)+(.779+.061*n)*rush+fireHiss
      }else signal=gritTone*.539+flare*.38*(.068*jet(n)+.167*bottom+.117*grain+.151*bright)
    }else if(steam){
      const steamAge=Math.max(0,t-.007)
      // The first splash displaces a pocket of air. A softer second wave
      // follows as moisture soaks the surrounding bed.
      const surge=Math.max(0,steamAge-.172)
      const front=(1-Math.exp(-steamAge/.078))*Math.exp(-steamAge/.248)+
        .445*(1-Math.exp(-surge/.088))*Math.exp(-surge/.266)
      if(--rasp<=0){
        grit=rng()**2*.36
        rasp=(.0007+rng()**2*.034)*rate
      }
      grit*=Math.exp(-1/(.00073*rate))
      const bristle=(.09+.741*grit+Math.abs(pressure)*.311)*bright
      const rush=.043*jet(n)+.038*board(n)+.039*fibre(n)
      signal=front*(.137*bottom+.127*grain+rush+bristle)
      // Decorrelate the high spray while keeping the main surge centred.
      spray+=hp*(rng()*2-1-spray);fizz+=mid*(spray-fizz)
      const tail=front*(.061+.266*grit)*(spray-fizz)
      L[i]+=tail
      R[i]-=tail*.612
    }else if(gust||catching){
      const age=Math.max(0,t-(gust?.008:.015))
      const air=(1-Math.exp(-age/(gust?.079:.064)))*Math.exp(-age/(gust?.112:.159))
      const wick=profile==='wick'||profile==='oil'||profile==='match'
      const band=gust?.216*bottom+.117*jet(n)+.469*grain+.131*bright:
        (wick?.176:.743)*bottom+(wick?.062:.19)*jet(n)+.215*grain+.104*bright
      signal=air*(gust?.64:wick?.51:.832)*band*(.81+Math.abs(pressure)*2.77)
    }else if(cue==='valve'){
      const a=Math.max(0,t-.071)
      signal=(1-Math.exp(-a/.013))*Math.exp(-a/.084)*(.066*jet(n)+.198*bottom+.149*grain+.044*bright)
    }
    const reflected=i>rate*.018?L[i-Math.ceil(rate*.018)]:0
    exhale+=.39*(reflected-exhale)
    L[i]+=signal
    R[i]+=signal*.932+.147*exhale
  }
}
function makeBurst(profile,seed,sampleRate,strength,pan,distance,cue='impact',force=strength){
  if(!Object.hasOwn(cues,cue))throw new RangeError('Unknown sound cue: '+cue)
  const rng=dice(seed,profile)
  const steel=profile==='forge',timber=['wood','embers','stove','torch','barrel','brazier','sconce','wild','city','wall'].includes(profile)
  const count=Math.max(8,Math.round(sampleRate*(cues[cue]||(steel?.64:timber?.167:.42))))
  const left=new Float32Array(count),right=new Float32Array(count)
  if(cue==='spark'){
    crack('arc',seed,sampleRate,left,right,1.08)
    const insulator=resonance(3028,1063,sampleRate),cap=resonance(734,921,sampleRate)
    const metal=resonance(1743+42*rng(),63,sampleRate)
    const dl=Math.round(.0091*sampleRate),dr=Math.round(.0134*sampleRate)
    let l=0,r=0
    for(let i=0;i<count;i++){
      const n=(rng()*2-1)*Math.exp(-i*378/sampleRate)
      const snap=(.33*insulator(n)+.64*cap(n))*Math.exp(-i*211/sampleRate)+.182*metal(n)
      l+=.42*((i>=dl?right[i-dl]:0)-l)
      r+=.38*((i>=dr?left[i-dr]:0)-r)
      left[i]+=snap+.274*l
      right[i]+=.88*snap+.236*r
    }
  }else if(cue==='collapse')collapse(profile,rng,sampleRate,left,right,seed)
  else if(cue!=='impact')actionSound(cue,rng,sampleRate,left,right,profile)
  else if(steel)anvil(rng,sampleRate,left,right,force)
  else if(timber||profile==='arc'||profile==='lava'||profile==='smelt'){
    crack(profile,seed,sampleRate,left,right,profile==='arc'?.93:profile==='embers'?.454:.687)
  }else{
    const low=pole(327,sampleRate),air=pole(4241,sampleRate)
    let l=0,h=0
    for(let i=0;i<count;i++){
      const n=rng()*2-1,t=i/sampleRate
      l+=low*(n-l)
      h+=air*(n-h)
      const level=(1-Math.exp(-t/.008))*Math.exp(-t/.073)
      left[i]=right[i]=level*(1.37*l+.17*(h-l))
    }
  }
  const reach=strength/(1+distance*.018)
  const gainL=reach*Math.sqrt(1-pan),gainR=reach*Math.sqrt(1+pan)
  for(let i=0;i<count;i++){
    const env=Math.min(1,i/(.00019*sampleRate),(count-1-i)/(.011*sampleRate))
    left[i]=.94*Math.tanh(left[i]*gainL*env)
    right[i]=.94*Math.tanh(right[i]*gainR*env)
  }
  return [left,right]
}

const ready=new WeakMap()
const loaded=new WeakSet()
/** Call after a gesture to enable an endless generator on the audio thread.
 * Hosts without a worklet use the deterministic crossfaded buffer path. */
export async function prepareFireSound(context){
  if(!context?.audioWorklet?.addModule||typeof AudioWorkletNode==='undefined')return false
  let pending=ready.get(context)
  if(!pending){
    pending=context.audioWorklet.addModule(new URL('./acoustics.js',import.meta.url).href)
      .then(()=>{loaded.add(context);return true})
      .catch(()=>{ready.delete(context);return false})
    ready.set(context,pending)
  }
  return pending
}

function ramp(param, context, value, duration) {
  const time = context.currentTime ?? 0
  if (param.cancelAndHoldAtTime) param.cancelAndHoldAtTime(time)
  else {
    const current = Number.isFinite(param.value) ? param.value : 0
    param.cancelScheduledValues?.(time)
    param.setValueAtTime?.(current, time)
  }
  if (param.linearRampToValueAtTime) param.linearRampToValueAtTime(value, time + duration)
  else param.value = value
}

// Continuous controls can be refreshed every picture. Retarget the
// smoothed value without cancelling a ramp in a running render quantum.
// The finite linear fades above are reserved for voice lifetimes.
function follow(param,context,value,duration){
  if(param.setTargetAtTime)param.setTargetAtTime(value,context.currentTime??0,duration*.27)
  else ramp(param,context,value,duration)
}

function putBuffer(context, left, right, sampleRate = context.sampleRate) {
  const buffer = context.createBuffer(2, left.length, sampleRate)
  if (buffer.copyToChannel) {
    buffer.copyToChannel(left, 0)
    buffer.copyToChannel(right, 1)
  } else {
    buffer.getChannelData(0).set(left)
    buffer.getChannelData(1).set(right)
  }
  return buffer
}

/** Create a looping stereo fire bus. Call from the host's audio-enabling gesture. */
export function createFireSound({
  context, destination = context?.destination, seed = 1, profile = 'wood',
  intensity = .62, wind = 0, distance = 0, pan = 0, gain = .34, drive = 1
} = {}) {
  if (!context || !destination) throw new TypeError('Supply an audio context and destination')
  if (!Number.isInteger(seed)) throw new TypeError('seed must be an integer')
  if (!Number.isInteger(context.sampleRate) || context.sampleRate < 8000) throw new TypeError('The audio context needs a valid sample rate')
  if (context.state === 'closed') throw new Error('The audio context is closed')
  if (typeof context.createBuffer !== 'function' || typeof context.createBufferSource !== 'function' || typeof context.createGain !== 'function') {
    throw new TypeError('The audio context must support buffers, buffer sources and gain nodes')
  }
  // Fire detail lives below 12 kHz. A 24 kHz live bed keeps profile swaps quick on high-rate devices.
  const liveRate = Math.min(24000, context.sampleRate)

  const state = {
    profile: normaliseProfile(profile),
    intensity: clamp(intensity, 0, 1, 'intensity'),
    wind: clamp(wind, 0, 1, 'wind'),
    distance: clamp(distance, 0, 100000, 'distance'),
    pan: clamp(pan, -1, 1, 'pan'),
    gain: clamp(gain, 0, 1, 'gain'),
    drive: clamp(drive, 0, 2, 'drive')
  }
  const master = context.createGain()
  const fuel = context.createGain()
  const airFilter = typeof context.createBiquadFilter === 'function' ? context.createBiquadFilter() : null
  const stereoPan = typeof context.createStereoPanner === 'function' ? context.createStereoPanner() : null
  const effectiveGain = settings => settings.gain/(1+settings.distance*.018)
  const cutoff = settings => Math.max(120, Math.min(context.sampleRate * .45,
    16000 / (1 + settings.distance * .012) + settings.wind * 1800))
  master.gain.value = effectiveGain(state)
  master.connect(destination)
  if (airFilter) {
    airFilter.type = 'lowpass'
    airFilter.frequency.value = cutoff(state)
    if(airFilter.Q)airFilter.Q.value=-3
    airFilter.connect(stereoPan ?? master)
  }
  if (stereoPan) {
    stereoPan.pan.value = state.pan
    stereoPan.connect(master)
  }
  const output=airFilter??stereoPan??master
  fuel.gain.value=response(state.intensity)
  fuel.connect(output)
  const voices = new Set()
  let disposed = false
  let revision = 0
  let burstCount = 0

  function disconnectBus() {
    try { fuel.disconnect() } catch {}
    try { airFilter?.disconnect() } catch {}
    try { stereoPan?.disconnect() } catch {}
    try { master.disconnect() } catch {}
  }

  function cleanup(voice) {
    if (voice.ended) return
    voice.ended = true
    if(voice.live){
      voice.source.onprocessorerror=null
      voice.source.port.onmessage=null
      voice.source.port.close()
    }else voice.source.onended=null
    try { voice.source.disconnect() } catch {}
    try { voice.gain.disconnect() } catch {}
    voices.delete(voice)
    if (disposed && voices.size === 0) disconnectBus()
  }

  function buildVoice(settings,salt,fadeIn=true){
    const live=loaded.has(context)
    const source=live?new AudioWorkletNode(context,processorName,{
      numberOfInputs:0,numberOfOutputs:1,outputChannelCount:[2],
      processorOptions:{profile:settings.profile,seed:seed^salt,intensity:settings.intensity,wind:settings.wind,drive:settings.drive}
    }):context.createBufferSource()
    const voiceGain=context.createGain()
    const voice={source,gain:voiceGain,profile:settings.profile,bed:true,live,ended:false,stopped:false}
    if(live){
      source.port.onmessage=e=>{if(e.data==='ended')cleanup(voice)}
      source.onprocessorerror=()=>cleanup(voice)
    }else{
      const data=renderFireSound({
        profile:settings.profile,intensity:1,seed:seed^salt,sampleRate:liveRate,
        duration:5.2,loop:true,loopFade:.14
      })
      source.buffer=putBuffer(context,...data,liveRate)
      source.loop=true
      if(source.playbackRate)source.playbackRate.value=engineRate(settings.profile,settings.intensity)
      source.onended=()=>cleanup(voice)
    }
    voiceGain.gain.value=fadeIn?0:1
    source.connect(voiceGain)
    voiceGain.connect(fuel)
    voices.add(voice)
    try{
      if(!live)source.start()
      if(fadeIn)ramp(voiceGain.gain,context,1,START_FADE)
    }catch(error){cleanup(voice);throw error}
    return voice
  }

  let current = buildVoice(state, revision, true)

  function retire(voice, duration) {
    if (!voice || voice.ended || voice.stopped) return
    voice.stopped = true
    ramp(voice.gain.gain, context, 0, duration)
    if(voice.live){
      voice.source.port.postMessage({stop:context.state==='running'?duration+.015:0})
      if(context.state!=='running')cleanup(voice)
      return
    }
    try { voice.source.stop((context.currentTime ?? 0) + duration + .015) }
    catch { cleanup(voice) }
    // A halted clock never reaches the end of a fade, so onended stays silent.
    if(context.state!=='running')cleanup(voice)
  }

  function set(patch = {}) {
    if (disposed) return false
    if (context.state === 'closed') throw new Error('The audio context is closed')
    if (!patch || typeof patch !== 'object' || Array.isArray(patch)) throw new TypeError('set expects a control object')
    const allowed = ['profile', 'intensity', 'wind', 'distance', 'pan', 'gain', 'drive']
    for (const key of Object.keys(patch)) if (!allowed.includes(key)) throw new RangeError(`Unknown fire control: ${key}`)
    const next = { ...state }
    if (patch.profile !== undefined) next.profile = normaliseProfile(patch.profile)
    if (patch.intensity !== undefined) next.intensity = clamp(patch.intensity, 0, 1, 'intensity')
    if (patch.wind !== undefined) next.wind = clamp(patch.wind, 0, 1, 'wind')
    if (patch.distance !== undefined) next.distance = clamp(patch.distance, 0, 100000, 'distance')
    if (patch.pan !== undefined) next.pan = clamp(patch.pan, -1, 1, 'pan')
    if (patch.gain !== undefined) next.gain = clamp(patch.gain, 0, 1, 'gain')
    if (patch.drive !== undefined) next.drive = clamp(patch.drive, 0, 2, 'drive')
    const changed = allowed.filter(key => next[key] !== state[key])
    if (!changed.length) return false

    const rebuild = changed.includes('profile')
    let replacement
    if (rebuild) replacement = buildVoice(next, ++revision, true)
    Object.assign(state, next)
    const levelChange=changed.includes('intensity')
    if(changed.includes('gain')||changed.includes('distance'))follow(master.gain,context,effectiveGain(state),.07)
    if(levelChange)follow(fuel.gain,context,response(state.intensity),.065)
    if(airFilter&&(changed.includes('distance')||changed.includes('wind')))follow(airFilter.frequency,context,cutoff(state),.11)
    if(stereoPan&&changed.includes('pan'))follow(stereoPan.pan,context,state.pan,.09)
    if(levelChange||changed.includes('drive')||changed.includes('wind')){
      for (const voice of voices) {
        if(voice.live&&!voice.stopped)voice.source.port.postMessage({intensity:state.intensity,wind:state.wind,drive:state.drive})
        if(levelChange&&voice.bed&&voice.source.playbackRate)follow(voice.source.playbackRate,context,engineRate(voice.profile,state.intensity),.15)
      }
    }
    if (replacement) {
      const previous = current
      current = replacement
      retire(previous, VOICE_FADE)
    }
    return true
  }

  function burst(strength = 1, pan = 0, cue = 'impact') {
    if (disposed) return false
    strength = clamp(strength, 0, 1, 'strength')
    if (strength === 0 || (cue==='impact' && state.intensity === 0)) return false
    const [left, right] = makeBurst(state.profile, seed + (++burstCount * 7919), liveRate,
      strength, clamp(pan,-1,1,'burst pan'), 0,cue)
    const buffer = putBuffer(context, left, right, liveRate)
    const source = context.createBufferSource()
    const burstGain = context.createGain()
    const voice = { source, gain: burstGain, ended: false, stopped: false }
    source.buffer = buffer
    burstGain.gain.value = 1
    source.connect(burstGain)
    burstGain.connect(cue==='impact'?fuel:output)
    source.onended = () => cleanup(voice)
    voices.add(voice)
    try { source.start() }
    catch (error) { cleanup(voice); throw error }
    return true
  }

  return {
    set,
    burst,
    // A suspended context cannot finish a fade. Scene changes and
    // seeks can explicitly discard buffered contacts at the cut.
    clearBursts() {
      if(disposed)return
      for(const voice of voices)if(!voice.bed){
        if(context.state==='running')retire(voice,.008)
        else{
          try{voice.source.stop()}catch{}
          cleanup(voice)
        }
      }
    },
    dispose(immediate=false) {
      if (disposed) return
      disposed = true
      if(immediate){
        for(const voice of voices){
          if(voice.live)voice.source.port.postMessage({stop:0})
          else {try{voice.source.stop()}catch{}}
          cleanup(voice)
        }
        disconnectBus()
        return
      }
      if (context.state !== 'closed') ramp(master.gain, context, 0, .025)
      for (const voice of [...voices]) {
        retire(voice, context.state === 'closed' ? 0 : .025)
        // Also drop voices which were still fading when the clock stopped.
        if (context.state !== 'running') cleanup(voice)
      }
      if (voices.size === 0) disconnectBus()
    },
    get streaming() {return loaded.has(context)},
    get profile() { return state.profile },
    get intensity() { return state.intensity },
    get wind() { return state.wind },
    get drive() { return state.drive },
    get distance() { return state.distance },
    get pan() { return state.pan },
    get gain() { return state.gain },
    get disposed() { return disposed }
  }
}
