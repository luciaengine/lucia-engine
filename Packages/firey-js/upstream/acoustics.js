// Standalone ES module, used by the AudioWorklet and the offline renderer.
// All excitation is generated here. There are no sampled impulse responses,
// recordings, fetches, dependencies or per-block allocations.
const tau=Math.PI*2
const shape=(gain,low,mid,air,rate,snap,space,breath,spool=0)=>({gain,low,mid,air,rate,snap,space,breath,spool})
export const timbres=Object.freeze({
  wood:       shape(1.68,.052,.054,.013,12.41,.671,.079,.236),
  embers:     shape(1.74,.019,.016,.004,5.11,.336,.086,.24),
  stove:      shape(1.13,.084,.093,.016,13.3,.479,.341,.23),
  barrel:     shape(1.09,.106,.123,.023,15.2,.53,.385,.314),
  torch:      shape(1.13,.072,.077,.022,6.48,.219,.095,.29),
  sconce:     shape(1.05,.061,.083,.013,6.94,.274,.583,.196),
  brazier:    shape(1.29,.063,.078,.016,9.73,.393,.14,.278),
  wick:       shape(.131,.013,.024,.011,.31,.033,.08,.19),
  oil:        shape(.21,.024,.028,.009,1.3,.04,.21,.18),
  match:      shape(.417,.021,.029,.019,11,.094,.071,.323),
  lighter:    shape(.27,.018,.036,.014,2.1,.047,.107,.18),
  gas:        shape(.67,.048,.088,.034,.19,.04,.184,.146),
  blast:      shape(.87,.309,.251,.118,5,.13,.06,.37),
  wild:       shape(.994,.269,.192,.076,63,.667,.201,.49),
  city:       shape(.89,.365,.196,.059,22,.786,.645,.38),
  wall:       shape(.91,.219,.213,.063,25,.32,.11,.286),
  dragon:     shape(.916,.348,.253,.088,7,.35,.472,.618),
  arc:        shape(.68,.054,.11,.091,154,1.027,.371,.21),
  forge:      shape(.83,.145,.153,.042,27,.437,.48,.41),
  smelt:      shape(.73,.133,.119,.024,12,.356,.41,.388),
  pour:       shape(.81,.133,.182,.056,78,.491,.494,.32),
  lava:       shape(.784,.215,.105,.032,5,.51,.183,.47),
  magma:      shape(.737,.319,.126,.024,9,.51,.631,.53),
  magic:      shape(.62,.091,.053,.014,2.2,.12,.76,.66),
  afterburner:shape(.85,.441,.358,.142,4,.098,.142,.27,1),
  methalox:   shape(.83,.581,.39,.151,21,.29,.221,.37,.44),
  vacuum:     shape(.052,.031,.011,0,0,0,.026,.29),
  hall:       shape(.28,.057,.032,.003,0,0,.18,.27),
  pyroclastic:shape(.934,.573,.27,.059,23,.521,.391,.61)
})
// Excitation band centres and widths. The bottom octave is coherent across
// the ears. Higher modes have separate left and right excitation.
const modes={
  wood:[116,161,533,634], embers:[181,293,913,871], stove:[103,126,356,385],
  barrel:[144,66,536,784], torch:[206,187,788,895], sconce:[148,157,552,604], brazier:[164,137,693,771],
  wick:[247,289,1086,1263], oil:[202,111,703,426], match:[355,367,1849,2325],
  lighter:[341,216,1036,966], gas:[276,127,937,1461], blast:[96,127,617,1036],
  wild:[97,124,373,621], city:[62,81,311,496], wall:[131,138,507,731],
  dragon:[78,66,462,579], arc:[159,196,1856,2225], forge:[115,151,691,816],
  smelt:[96,117,493,487], pour:[143,174,963,1509], lava:[54,57,247,271],
  magma:[39,56,184,121], magic:[158,96,616,178],
  afterburner:[102,148,619,790], methalox:[61,67,244,311], vacuum:[46,28,139,73],
  hall:[109,54,369,121], pyroclastic:[48,63,182,245]
}
export const pole=(hz,rate)=>1-Math.exp(-tau*Math.min(hz,rate*.46)/rate)
export function dice(seed,name){
  let x=seed^0x72bd7e51
  for(let i=0;i<name.length;i++)x=Math.imul(x^name.charCodeAt(i),16777619)
  x||=0x9e3779b9
  return ()=>{
    x^=x<<13
    x^=x>>>17
    x^=x<<5
    return (x>>>0)/4294967296
  }
}
export function resonance(hz,bandwidth,rate){
  const r=Math.exp(-Math.PI*bandwidth/rate)
  const w=tau*Math.min(hz,rate*.4)/rate
  const a=2*r*Math.cos(w), b=-r*r
  const gain=Math.sin(w)*Math.sqrt(1-r*r)
  let current=0,previous=0
  return input=>{
    const value=gain*input+a*current+b*previous
    previous=current;current=value
    return value
  }
}

// A hairline fissure vents, then a short cascade of much smaller
// cracks follows. The pressure attack is softer than the high-frequency
// fibre snap. Long, low impulses belong to rock, not to dry hardwood.
function vent(p,rng,rate,weight,pan,deep,electric,delay){
  const tone=deep?.22:electric?1.56:1
  const size=Math.pow(Math.min(1,weight),.56)
  const span=(.00039+.00246*rng()**1.67+.00251*size)*(deep?6.63:electric?.34:1)
  const base=tone*(681+3273*(1-size)**1.37+1413*rng())
  p.mute=Math.floor(delay*rate)
  p.tail=Math.ceil(span*6*rate)+p.mute
  p.step=tau*Math.min(base,rate*.39)/rate
  p.high=tau*Math.min(base*(1.736+.89*rng()),rate*.446)/rate
  p.decay=Math.exp(-1/(span*rate))
  p.open=pole(tone*(2871+8121*rng()),rate)
  p.relax=pole(tone*(757+1716*rng()),rate)
  p.level=1
  p.fast=p.slow=p.past=p.pressure=p.attack=0
  p.strike=pole((deep?214:electric?3800:1469)*(.78+rng()*.57),rate)
  p.phase=rng()*tau;p.angle=rng()*tau
  // A larger fracture first pushes air, then excites the fibre wall.
  // Randomise its bandwidth independently of the noise in the vent.
  // A damped two-pole impulse keeps the leading half-cycle broadband.
  const toneHz=321+614*(1-size)+328*rng()
  const a=tau*toneHz/rate,loss=Math.exp(-Math.PI*(71+516*rng()**2)/rate)
  p.k=2*loss*Math.cos(a);p.j=-loss*loss
  p.body=0;p.prev=-Math.sin(a)*(.34+.68*rng())
  p.maturity=deep||electric?0:Math.min(1,1.51*size)
  p.tip=(.52+.44*rng())*(deep||electric?1:.821)
  p.weight=weight*(rng()>.5?1:-1)
  p.sideL=Math.sqrt(1-pan)
  p.sideR=Math.sqrt(1+pan)
}

function fracture(p,n,deep){
  const u=p.level
  p.attack+=p.strike*(1-p.attack)
  p.fast+=(p.open*(.34+u*.66))*(n-p.fast)
  p.slow+=p.relax*(p.fast-p.slow)
  p.pressure+=.37*(p.slow-p.pressure)
  p.phase+=p.step*(.972+.058*u+.078*n)
  p.angle+=p.high*(.983+.061*u+.104*n)
  const snap=(Math.sin(p.phase)*.618+Math.sin(p.angle)*.382)*u*u
  const grain=p.fast-p.slow
  const resonance=p.k*p.body+p.j*p.prev
  p.prev=p.body;p.body=resonance
  const hard=p.tip*(.379*snap+1.071*grain+.23*(n-p.past)*u)
  const core=deep?.153*snap+.81*p.pressure+.397*p.slow+.29*grain:
    hard+.439*p.slow+p.maturity*(.735*resonance+.479*p.pressure)
  p.past=n
  p.level*=p.decay
  return p.weight*u*p.attack*core
}

// Generate a single irregular, localised crack. A small delayed reflection
// gives the attack depth even when the host only provides stereo output.
export function crack(name,seed,rate,left,right,amount,pan=0){
  const rng=dice(seed,name)
  const deep=['lava','magma','methalox','pyroclastic'].includes(name)
  const electric=name==='arc'
  const p={}
  const n=2+Math.floor(5*rng())
  for(let j=0;j<n;j++){
    const delay=j===0?0:.0008+.076*rng()**1.87
    const weight=j===0?.521+.241*rng():.029+.334*rng()**1.87
    vent(p,rng,rate,weight,pan,deep,electric,delay)
    for(let i=p.mute;i<Math.min(p.tail,left.length);i++){
      const v=amount*fracture(p,rng()*2-1,deep)
      left[i]+=v*p.sideL;right[i]+=v*p.sideR
    }
  }
}

// Gas under a viscous surface. Pressure lifts the cap, escapes through
// a widening vent and leaves a damped cavity. A second, smaller release
// interrupts some tails. Each cavity stays in one place in the stereo bed.
function pockets(seed,rate,profile){
  const pour=profile==='pour',deep=profile==='magma'
  const rand=dice(seed,'fumarole')
  const voices=Array.from({length:6},()=>({}))
  let next=rate*(.04+rand()*.16),count=0
  return function swell(n,grit,power){
    if(--next<=0&&count<voices.length){
      const size=rand(),v=voices[count++]
      v.t=0
      v.dt=1/(rate*(.139+.286*size+.059*rand())*(pour?.336:deep?1.29:1))
      v.hz=tau*(119+236*(1-size)**1.27+63*rand())*(pour?1.93:deep?.659:.724)/rate
      v.loss=(pour?.052:deep?.164:.119)+.093*rand()
      v.x=v.velocity=v.dust=0
      v.weight=(.176+.268*size)*(.37+.72*rand())*(pour?.366:deep?.78:.866)
      v.rupture=.146+.131*rand()
      v.second=rand()<.52?.24+.55*rand():0
      v.pan=(rand()-.5)*1.31
      next=rate*(.052+.719*rand()**2.137)*(pour?.174:deep?.87:1)/(.45+.72*power)
    }
    let sum=0,stereo=0
    for(let k=count-1;k>=0;k--){
      const v=voices[k],t=v.t
      const gap=t-v.rupture,u=1-t
      const strain=Math.max(0,1-Math.abs(gap)*6.2)
      const second=v.second*Math.max(0,1-Math.abs(gap-.253)*11.3)
      const pulse=(strain+.93*second)**2
      const frequency=Math.min(1.19,v.hz*(.736+.354*t+.412*strain+.319*second+.094*n))
      const burst=gap>0?(1-Math.exp(-gap*218))/(1+gap*26):0
      const excite=pulse*(.39+1.72*n)+burst*(1.03*grit-1.24)
      v.velocity+=frequency*(excite-v.x-v.loss*v.velocity)
      v.x+=v.velocity*frequency
      v.dust+=.167*(grit-v.dust)
      const pressure=v.weight*u*u*(v.x+.29*v.velocity+.37*burst*v.dust+.134*second*grit)
      sum+=pressure;stereo+=pressure*v.pan
      v.t+=v.dt
      if(v.t>=1){voices[k]=voices[--count];voices[count]=v}
    }
    swell.side=stereo
    return sum
  }
}

// Air escaping through a narrow channel can whistle briefly. Drive
// several overlapping, leaky resonators with turbulent air. Their quiet
// tails keep fine detail present between the louder fracture events.
function channels(rate,profile,rand){
  const wet=profile==='pour',ember=profile==='embers',torch=profile==='torch'||profile==='sconce'
  const thermal=wet||profile==='smelt'||profile==='forge'
  const f=wet?1.37:torch?1.24:ember?.691:1
  const body=resonance(707*f,291,rate),edge=resonance(2363*f,139,rate)
  const grain=resonance(4472*f,773,rate),air=resonance(3361*f,1722,rate)
  let next=rand()*rate,life=0,gate=0,level=0,side=0,q=0
  const step=pole(ember?5.3:thermal?8.6:6.34,rate)
  return function hiss(n,pressure){
    if(--next<=0){
      const size=rand()
      life=(.031+(ember?.171:.337)*size*size)*rate
      level=(.005+.037*rand()**1.57)*(ember?.064:torch?.313:wet?1.306:thermal?.741:.353)
      next=life+rate*(.13+(ember?4.37:wet?.45:1.896)*rand()**1.51)
      side=(rand()-.5)*1.24
    }
    const cut=--life>0?1:0
    gate+=step*(cut-gate)
    q+=.063*(n-q)
    const v=level*gate*(.77+.623*pressure)*(ember?.81+.354*Math.abs(n):1)
    hiss.side=side
    return v*(.367*body(n)+.317*edge(n)+.536*grain(n)+.799*air(n)+.21*(n-q))
  }
}

// A large cavity rings only when the pressure excites it. The two
// outlets share air at low frequency and have independent upper modes.
function cavity(profile,rate){
  const magic=profile==='magic',hall=profile==='hall',throat=profile==='dragon'
  const pipe=profile==='barrel',rocket=profile==='methalox',gas=profile==='gas'
  const bowl=profile==='brazier'
  const hz=bowl?395:magic?274.7:hall?831:throat?146:pipe?288:rocket?181:gas?471:412
  const width=bowl?26:magic?3.38:hall?7.34:throat?39:pipe?57:rocket?91:gas?69:88
  const a=resonance(hz,width,rate),b=resonance(hz*1.496,width*.864,rate)
  const c=resonance(hz*2.013,width*2.38,rate),d=resonance(hz*3.097,width*2.86,rate)
  const volume=bowl?.029:magic?.154:hall?.031:throat?.236:pipe?.117:rocket?.119:gas?.043:.034
  return function echo(n,s,gust,draft){
    const lower=a(n)*(.72+.16*gust)+b(s)*(.46+.261*draft)
    const left=c(n)*(.36+.134*gust),right=d(s)*(.24+.227*draft)
    echo.side=(left-right)*volume
    return (lower+left+right)*volume
  }
}

export function synthesis(profile,seed,rate,intensity=1,wind=0){
  const settings=timbres[profile],rng=dice(seed,profile)
  const [lo,loWidth,mid,midWidth]=modes[profile]
  const air=resonance(1.3,1.95,rate),flap=resonance(9.71,12.7,rate)
  const shiver=resonance(36.8,43.2,rate)
  const floor=resonance(lo,loWidth,rate)
  const larynx=resonance(lo*1.94,loWidth*1.88,rate)
  const left=resonance(mid,midWidth,rate),right=resonance(mid,midWidth,rate)
  const airL=resonance(2633,3460,rate),airR=resonance(2981,3651,rate)
  const timber=['wood','embers','stove','barrel','brazier','torch','sconce'].includes(profile)
  const near=timber||profile==='match'
  const wild=profile==='wild'||profile==='city'
  const trail=timber||wild||profile==='forge'||profile==='pour'||profile==='smelt'?
    channels(rate,profile,dice(seed,'vent'+profile)):null
  const shell=['magic','hall','dragon','barrel','brazier','methalox','gas','blast'].includes(profile)?cavity(profile,rate):null
  const arc=profile==='arc',turbine=profile==='afterburner'
  const lava=profile==='lava'||profile==='magma',thunder=profile==='pyroclastic',rocket=profile==='methalox'
  const deep=rocket||thunder||lava, magic=profile==='magic',hall=profile==='hall'
  const roar=turbine||rocket||thunder||wild||profile==='blast'||profile==='wall'||profile==='dragon'
  const liquid=lava||profile==='pour'?pockets(seed,rate,profile):null
  const decay=pole(7400,rate),eddy=pole(893,rate),sub=pole(31,rate)
  const puffStep=tau*(arc?97:turbine?111:hall?83:magic?147:68)/rate
  const wheelStep=tau*(turbine?981:hall?446:magic?220.28:179)/rate
  const smooth=pole(6,rate),volume=.66*settings.gain
  const wall=profile==='sconce'
  const responseL=new Float32Array(Math.ceil((wall?.0041:.0217)*rate)),responseR=new Float32Array(Math.ceil((wall?.0073:.0273)*rate))
  const washL=new Float32Array(Math.ceil(.0741*rate)),washR=new Float32Array(Math.ceil(.0919*rate))
  const active=Array.from({length:34},()=>({}))
  let count=0,silence=rng()*.024*rate
  let L=0,R=0,lf=0,rf=0,rx=0,ry=0,l=0,r=0,il=0,ir=0,low=0,old=0
  let phase=0,wheel=0,pitch=0
  const ember=profile==='embers'
  const cool=Math.exp(-1/((ember?.083:.126)*rate))
  let strength=intensity,breeze=wind,release=0,impulse=1,delayed=1
  const inertial=pole(1.17,rate)
  function group(activity){
    const w=arc?.114+.456*rng()**1.68:deep?.063+.315*rng()**2:
      timber?.019+.493*rng()**3.84:
      near||wild?.033+.411*rng()**4.39:.046+.419*rng()**3.8
    const pan=(rng()-.5)*(near?1.693:wild?1.828:1.25)
    if(near)release=Math.min(1.44,release+.03+w*.748)
    const n=arc?1:1+Math.floor(rng()**1.76*(near?3.92:3.71))
    for(let i=0;i<n&&count<active.length;i++){
      const weight=i===0?w:w*(.11+.48*rng())
      const delay=i?.00056+(.057+.0067*i)*rng()**1.79:0
      vent(active[count++],rng,rate,weight,pan,deep,arc,delay)
    }
    // A chain of small fractures is much more likely just after a
    // strong release. Pocket intensity subsequently falls back to rest.
    const burst=near?(.716+Math.min(1.97,release*2.7)):1
    const wait=-Math.log(Math.max(.0000001,rng()))/Math.max(.0001,settings.rate*activity*burst)
    silence=rate*(.0007+wait)
  }
  return function process(outL,outR,power=1,windSpeed=0,drive=1){
    for(let i=0;i<outL.length;i++){
      strength+=smooth*(power-strength)
      breeze+=smooth*(windSpeed-breeze)
      impulse+=smooth*(drive-impulse)
      delayed+=inertial*(drive-delayed)
      const rush=Math.max(-.51,Math.min(.73,(impulse-delayed)*1.93))
      const n=rng()*2-1,ns=rng()*2-1
      const a=n*.479+(rng()*2-1)*.878,b=n*.479+(rng()*2-1)*.878
      const draft=air(rng()*2-1),gust=flap(rng()*2-1),grains=shiver(ns)
      const pressure=Math.max(.15,1+settings.breath*(.87*draft+.53*gust+.17*grains)+breeze*.37*gust+.52*rush)
      const agitation=Math.max(.21,1+.47*draft+.51*gust+.31*grains+breeze*.42+.931*rush)
      const throttle=1-settings.spool*.32*(1-strength)
      phase=(phase+puffStep*throttle*(1+.037*draft+.028*gust))%tau
      wheel=(wheel+wheelStep*throttle*(1+.009*draft+.004*gust))%tau
      pitch=(pitch+wheelStep*1.023*(1+.014*draft))%tau
      L+=decay*(a-L);R+=decay*(b-R)
      lf+=eddy*(L-lf);rf+=eddy*(R-rf)
      const bass=floor(n),lowMid=larynx(ns)
      let common=settings.low*(.94*bass+.447*lowMid)
      let hiss=settings.air*(profile==='gas'?.89+.11*agitation:roar?.69+.31*agitation:.49+.51*agitation)
      if(arc){
        const edge=Math.max(.026,.51*Math.sin(phase)+.91*grains)
        common+=.021*Math.tanh(Math.sin(phase)*4.3)+.011*Math.sin(phase*3)
        hiss*=.47+edge*1.18
      }else if(roar){
        // Compression and release across the shear layer. The higher
        // harmonics track the input rather than a free-running carrier.
        const cell=bass+.49*lowMid
        const surge=Math.max(0,cell-.13)
        const shock=Math.tanh(cell*(rocket?2.16:1.55))
        hiss*=.813+.61*surge
        common+=settings.low*(.416*shock-.13*cell)
        if(turbine){
          const blades=.049*Math.sin(wheel)+.029*Math.sin(wheel*2)+.048*Math.sin(pitch)
          common+=blades*(.91+.26*gust)+.016*Math.sin(phase)
        }
        if(rocket)common+=.053*Math.sin(phase)*lowMid+.116*Math.tanh(surge*surge*2.7)*ns
        if(profile==='dragon')common+=.27*Math.tanh(Math.sin(phase)*.71+.739*lowMid)*(.56+.456*draft)
      }else if(magic){
        common+=.027*Math.sin(phase)+.017*Math.sin(wheel)*gust+.023*Math.sin(pitch)*draft
      }else if(hall){
        common+=.029*Math.sin(phase)+.012*Math.sin(wheel)+.006*Math.sin(pitch)
      }else if(profile==='gas'){
        common+=.009*Math.sin(wheel)*(.63+.22*draft)+.006*Math.sin(phase)
      }else if(near){
        // A vent briefly brightens the surrounding hiss. Between isolated
        // ember snaps allow the bed to settle almost to silence.
        release*=cool
        hiss*=(.272+release*.986)*(.593+.54*Math.max(0,lowMid)+.46*Math.max(0,grains))
        common*=(.89+.19*gust)*(ember?.42+.695*release:.897+.358*release)
      }
      const turbulence=(turbine||rocket)?.69+.31*strength:1
      const band=settings.mid*turbulence*(near?(ember?.23:.61)+.65*release:1)
      let x=(common+(left(a)*.85+lf*.45)*band+(airL(a)*.574+L-lf)*hiss)*pressure
      let y=(common+(right(b)*.85+rf*.45)*band+(airR(b)*.574+R-rf)*hiss)*pressure
      if(trail){
        const air=trail(ns,Math.max(-.7,gust))
        x+=air*(1-trail.side)
        y+=air*(1+trail.side)
      }
      if(shell){
        const tone=shell(n,ns,gust,draft)*(.84+.27*rush)
        x+=tone+shell.side*.81
        y+=tone-shell.side*.81
      }
      if(liquid){
        const pressure=liquid(n,ns,strength)
        x+=(pressure-liquid.side)*.727
        y+=(pressure+liquid.side)*.727
      }
      if(settings.rate&&--silence<=0)group(agitation*(.29+.71*strength))
      for(let j=count-1;j>=0;j--){
        const p=active[j]
        if(--p.mute<=0){
          const sample=fracture(p,rng()*2-1,deep)
          const v=(near?.327*Math.tanh(sample*3.07):sample)*settings.snap
          x+=v*p.sideL;y+=v*p.sideR
        }
        if(--p.tail<=0){
          active[j]=active[--count]
          active[count]=p
        }
      }
      const el=responseL[l],er=responseR[r],ml=washL[il],mr=washR[ir]
      rx+=.39*(el-rx);ry+=.34*(er-ry)
      responseL[l]=x+.136*ry;responseR[r]=y+.119*rx
      washL[il]=rx+.35*mr;washR[ir]=ry+.37*ml
      if(++l===responseL.length)l=0
      if(++r===responseR.length)r=0
      if(++il===washL.length)il=0
      if(++ir===washR.length)ir=0
      x+=settings.space*(.47*ry+.39*ml+.17*mr)
      y+=settings.space*(.47*rx+.39*mr+.17*ml)
      low+=sub*(x-low);old+=sub*(y-old)
      outL[i]=(x-.91*low)*volume
      outR[i]=(y-.91*old)*volume
    }
  }
}

export const processorName='firey-combustion'
if(typeof AudioWorkletProcessor!=='undefined'&&typeof registerProcessor==='function'){
  class FireProcessor extends AudioWorkletProcessor {
    constructor({processorOptions:opt}){
      super()
      this.synth=synthesis(opt.profile,opt.seed,sampleRate,opt.intensity,opt.wind)
      this.power=opt.intensity
      this.wind=opt.wind
      this.drive=opt.drive??1
      this.remaining=Infinity
      this.port.onmessage=({data})=>{
        if(data.stop!==undefined)this.remaining=Math.round(sampleRate*data.stop)
        else {this.power=data.intensity;this.wind=data.wind;this.drive=data.drive??1}
      }
    }
    process(inputs,outputs){
      const [left,right]=outputs[0]
      if(left&&right){
        this.synth(left,right,this.power,this.wind,this.drive)
        this.remaining-=left.length
        for(let i=0;i<left.length;i++){
          left[i]=.94*Math.tanh(left[i]*.95)
          right[i]=.94*Math.tanh(right[i]*.95)
        }
      }
      if(this.remaining>0)return true
      this.port.postMessage('ended')
      return false
    }
  }
  registerProcessor(processorName,FireProcessor)
}
