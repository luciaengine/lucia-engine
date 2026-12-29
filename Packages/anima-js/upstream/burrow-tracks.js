// Compact fits from the source windows and confidence limits in
// docs/MOTION.md. Angles are retargeted in the plane of the rig.
const RAD=Math.PI/180
const mole={
  frequencyHz:1.91,period:1/1.91,powerSeconds:.36,recoverySeconds:.18,
  powerFraction:.36/(.36+.18),recoveryFraction:.18/(.36+.18),
  retractionMetres:.0322,protractionMetres:.0402,
}
const clips=Object.freeze({
  'common-shrew':{
    duration:8,bodyGain:.25,headGain:.35,
    body:[-40,-44.5,-44.5,-44.5,-21.7,-7.6,-19.8,-5.7,2.9,1.2,-3.2,.1,1.4,-7.8,-1.7,-1.7],
    head:[-21.1,-28.6,-5.7,23.9,-16.4,-32.1,-33.1,-25.7,25.4,28.5,32.4,32.4,29.1,-13,-33.1,-33.1],
  },
  'common-vole':{
    duration:20,bodyGain:.55,headGain:.35,pawForward:.224,pawNormal:-.009,pawGain:.55,
    body:[20.8,20,19.6,25.2,22.6,25.9,26.2,22.4,22.1,22.9,20.7,26,26,26.1,26.7,26.7],
    head:[54.1,52,55.9,36.1,61.1,37.5,35.9,62.8,62.8,55.5,54.2,46.7,52.8,45,35.9,35.9],
  },
  'wood-mouse':{
    duration:13,bodyGain:.45,headGain:.35,pawForward:.688,pawNormal:.419,pawGain:.35,
    body:[-9.1,-3.8,-13.9,-24.5,-2.7,-17.9,-2.8,.4,-2.4,-9.5,-21.4,-12.1,-7.7,-16.2,-9.3,-27.8],
    head:[-30.5,-30.5,-30.5,16.5,25.7,3.4,22.1,27.4,22.9,23.9,27.7,22.4,22.8,17.9,25.8,21],
  },
  'edible-dormouse':{
    duration:16,bodyGain:.18,headGain:.12,bodyRelative:true,climb:true,
    body:[71.1,68.6,68.1,51.8,52.1,35.8,35.3,71.1,43,67,71.1,68.9,-29,4.8,-10,-29],
    head:[-43.4,5,-11.4,-43.4,-40.4,-43.4,9.7,-5.7,2.7,69.3,36.6,-33.2,47.7,67.4,67.1,20.1],
  },
  'european-hamster':{
    duration:9,bodyGain:.35,headGain:.35,pawForward:.28,pawNormal:.52,pawGain:.28,
    body:[-14.5,-15.2,-18,-19.6,-15.1,-8.2,-9.4,-18.9,-21.2,-12.6,-8.2,-10.2,-10,-20.8,-25.8,-19.5],
    head:[51.3,51.9,41.4,50.3,53.7,73.2,67.2,56.8,69.7,71.3,68.3,69.6,67.9,50.9,55.6,66.2],
  },
  'european-ground-squirrel':{
    duration:6,bodyGain:0,headGain:0,pawForward:null,pawSpread:.34,pawGain:.55,upright:true,
    body:Array(16).fill(68.5),
    head:Array(16).fill(3.3),
  },
  'alpine-marmot':{
    duration:5.7,bodyGain:.55,headGain:.5,pawForward:.31,pawNormal:-.27,pawGain:.6,upright:true,
    body:[56.8,56.8,48.9,41.5,42.5,43.9,42.8,37.7,35.6,36.4,42.3,42.7,44.5,47.8,50,47.4],
    head:[-20,-20.4,-24.8,-24.3,-13,-12.6,-13.5,-10.4,-9.3,-10.1,-11,-10.6,-2,1.9,1.5,1.9],
  },
})
const mean=values=>values.reduce((sum,value)=>sum+value,0)/values.length
const interpolate=(values,u)=>{
  const at=Math.min(values.length-1,Math.max(0,u*(values.length-1)))
  const i=Math.floor(at),j=Math.min(values.length-1,i+1),f=at-i
  return values[i]+(values[j]-values[i])*f
}
for(const clip of Object.values(clips)){
  clip.bodyMean=mean(clip.body)
  clip.headMean=mean(clip.head)
}
const fitAngle=(values,centre,gain,u)=>centre+(interpolate(values,u)-centre)*gain
const positive=time=>((time%1)+1)%1
const ease=value=>value*value*(3-2*value)

// The compacting stroke is an Eastern-mole XROMM proxy for European moles:
// Table 1 gives 0.36 s retraction, 0.18 s protraction and 1.91 Hz overall.
export function sampleBurrowTrack(key,action,seconds=0,phase=0,out={}){
  if(!Number.isFinite(seconds)||!Number.isFinite(phase))throw new TypeError('Expected finite burrow-track time and phase')
  if(key==='european-mole'&&action==='dig'){
    const cycle=positive(seconds/mole.period+phase/(Math.PI*2))
    const active=cycle<mole.powerFraction
    const power=active?cycle/mole.powerFraction:1
    const recovery=active?0:(cycle-mole.powerFraction)/mole.recoveryFraction
    const retraction=ease(power),protraction=ease(recovery)
    const unclosed=active?
      -mole.retractionMetres*retraction:
      -mole.retractionMetres+mole.protractionMetres*protraction
    // Close the cycle while retaining the measured unequal stroke distances.
    const residual=mole.protractionMetres-mole.retractionMetres
    const strokeMetres=unclosed-residual*cycle
    const peak=mole.retractionMetres+residual*mole.powerFraction
    const paw=-strokeMetres/peak
    out.period=mole.period
    out.frequencyHz=mole.frequencyHz
    out.powerSeconds=mole.powerSeconds
    out.recoverySeconds=mole.recoverySeconds
    out.powerFraction=mole.powerFraction
    out.recoveryFraction=mole.recoveryFraction
    out.retractionMetres=mole.retractionMetres
    out.protractionMetres=mole.protractionMetres
    out.phase=cycle
    out.power=power
    out.recovery=recovery
    out.strokeMetres=strokeMetres
    out.paw=paw
    out.work=2*paw-1
    out.active=active
    return out
  }
  if(key==='edible-dormouse'?action!=='climb':action!=='forage')return null
  const fit=clips[key]
  if(!fit)return null
  const u=Math.min(1,Math.max(0,seconds/fit.duration))
  const entryTime=Math.min(1,Math.max(0,seconds/.32))
  const entry=entryTime*entryTime*(3-2*entryTime)
  const body=fitAngle(fit.body,fit.bodyMean,fit.bodyGain,u)
  out.duration=fit.duration
  out.entry=entry
  out.bodyPitch=(fit.bodyRelative?body-fit.bodyMean:body)*RAD*entry
  // Image positive-normal motion points down. Invert it for Y-up.
  out.headPitch=-fitAngle(fit.head,fit.headMean,fit.headGain,u)*RAD*entry
  out.upright=fit.upright?out.bodyPitch:0
  out.pawForward=fit.pawForward==null?null:fit.pawForward*fit.pawGain*entry
  out.pawNormal=fit.pawNormal==null?null:fit.pawNormal*fit.pawGain*entry
  out.pawSpread=fit.pawSpread==null?null:fit.pawSpread*fit.pawGain*entry
  return out
}

export const burrowTrackInfo=Object.freeze({
  mole:Object.freeze({...mole}),
  small:Object.freeze({shrewSeconds:8,voleSeconds:20,woodMouseSeconds:13,hamsterSeconds:9,dormouseClimbSeconds:16}),
  bank:Object.freeze({marmotSeconds:5.7,groundSquirrelSeconds:6}),
})
