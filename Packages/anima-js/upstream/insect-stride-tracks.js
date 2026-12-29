import {clamp, mod, smooth} from './frame.js'

// Foot indices follow the six-anchor order used by the insect rigs:
// left/right front, left/right middle, left/right hind.
const desertAnt=Object.freeze({
  cycleSeconds:.10991,
  meanDuty:.62681,
  duty:Object.freeze([.524,.524,.627,.627,.542,.542]),
  phaseOffsets:Object.freeze([0,.5,.5,0,0,.5]),
  strideBodyLengths:.99,
  clearanceStrideRatio:.996/9.66,
  stanceSweepBodyLengths:Object.freeze([.519,.519,.648,.648,.536,.536]),
  // Wöhrl `p5l` column 36, rows 54–99; progress and height are thousandths.
  swingCurve:Object.freeze([
    Object.freeze([0,0]),Object.freeze([37,0]),Object.freeze([105,0]),
    Object.freeze([165,11]),Object.freeze([316,301]),Object.freeze([525,747]),
    Object.freeze([744,1000]),Object.freeze([907,685]),Object.freeze([1000,0]),
  ]),
})

const cockroach=Object.freeze({
  cycleSeconds:.334,
  // Three stance windows are extended by 11–17 ms where digitised
  // onsets leave two legs bearing weight. Stop at the shared overlap.
  pausePhase:.545,
  duty:Object.freeze([.55,.582,.604,.55,.62,.56]),
  phaseOffsets:Object.freeze([0,.42,.53,0,.13,.54]),
  clearanceStrideRatio:.40,
})

const tracks=Object.freeze({
  ant:desertAnt,
  'garden-ant':desertAnt,
  cockroach,
})

function curveValue(track,phase,lane){
  const count=track.length-1,p=clamp(phase)*count
  const i=Math.min(count-1,Math.floor(p)),f=p-i
  const a=track[i?i-1:1][lane],b=track[i][lane],c=track[i+1][lane]
  const d=track[Math.min(count,i+2)][lane]
  return .001*(b+.5*f*(c-a+f*(2*a-5*b+4*c-d+f*(3*(b-c)+d-a))))
}

export function insectStrideProfile(key){
  return tracks[key]??null
}

// cyclePhase is the body cycle, where 0 is a left-front touchdown. The
// returned phase, duty and swing progress are local to the selected foot.
// Reusing `out` avoids per-frame allocations in the field sampler.
export function sampleInsectStrideTrack(key,cyclePhase,footIndex,out={}){
  const profile=tracks[key]
  if(!profile||!Number.isFinite(cyclePhase)||!Number.isInteger(footIndex)||footIndex<0||footIndex>=6)return null
  // A positive onset follows the reference touchdown.
  const phase=mod(cyclePhase-profile.phaseOffsets[footIndex],1)
  const duty=profile.duty[footIndex]
  const planted=phase<duty
  const rawSwing=planted?0:(phase-duty)/(1-duty)
  out.phase=phase
  out.duty=duty
  out.planted=planted
  out.stance=planted?phase/duty:1
  out.swing=planted?0:profile.swingCurve?clamp(curveValue(profile.swingCurve,rawSwing,0)):smooth(0,1,rawSwing)
  out.lift=planted?0:profile.swingCurve?clamp(curveValue(profile.swingCurve,rawSwing,1)):Math.sin(Math.PI*rawSwing)**2
  return out
}
