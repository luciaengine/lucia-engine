// Compact image-plane fits from the licensed field clips documented in
// docs/MOTION.md. Head-down is positive in the source image;
// the rig retargeting applies only a conservative fraction of that angle.
const RAD=Math.PI/180
const lynxWalk=Object.freeze({period:1.05})
// The last three lanes are percentages. Vertical nose clearance uses
// the visible forepaw as a baseline. A negative value at the lip of
// the crevice is saturated at the local ground plane.
const forage=Object.freeze({
  'red-fox':Object.freeze({duration:8.5,gain:.12,sourceStart:50,sourceStep:.5,
    headDown:[59.6,61.3,58.8,60.5,60.8,58.9,56,53.9,56.1,56.9,49.5,41.2,40.4,47.3,47.3,43.6,42.7,47.9],
    level:[3,1,7,6,5,6,6,8,8,10,12,13,12,11,14,19,37,20],
    turn:[-2,-5,-3,0,0,-1,-6,-11,-11,-11,-11,-12,-12,-10,-12,-12,-13,-17],
    shoulder:[86,80,67,59,60,57,54,55,53,49,54,59,60,55,55,57,46,45]}),
  'brown-bear':Object.freeze({duration:3,gain:.12,sourceStart:6.4,sourceStep:.2,
    headDown:[68,67.6,64.2,68.3,66.4,62.9,67,68.6,66,59.4,49.9,52.4,52.8,54.2,55.8,54],
    level:[23,20,23,21,23,29,19,19,25,29,34,33,33,31,30,40],
    turn:[-10,-10,-3,-7,-8,-10,-4,-8,-9,-6,4,-1,0,1,-2,-3],
    shoulder:[-6,-6,-7,-6,-4,-4,-5,-4,-4,-4,-2,-3,-3,-4,-4,-6]}),
  raccoon:Object.freeze({duration:15,gain:.14,sourceStart:0,sourceStep:1,
    headDown:[28.6,27.8,53.1,76.6,65.4,63.8,67,70.5,50.6,27.4,21.3,24.4,23.2,11.7,11.1,23.2],
    level:[32,35,18,0,0,0,0,0,0,34,48,80,80,80,80,80],
    turn:[-18,-17,-5,-6,-12,-9,-11,-12,-14,-16,-16,-12,-15,-23,-22,-14],
    shoulder:[47,50,52,54,71,72,71,67,76,65,60,42,34,42,35,31]}),
})

const smooth=u=>u*u*(3-2*u)
function interpolate(values,u){
  const at=Math.min(values.length-1,Math.max(0,u*(values.length-1)))
  const i=Math.floor(at),j=Math.min(values.length-1,i+1),f=smooth(at-i)
  return values[i]+(values[j]-values[i])*f
}

export function sampleWildPredatorTrack(key,action,seconds=0,out={}){
  if(!Number.isFinite(seconds))throw new TypeError('Expected finite wild-predator track time')
  if(key==='lynx'&&action==='walk')return lynxWalk
  if(action!=='forage')return null
  const track=forage[key]
  if(!track)return null
  const u=Math.min(1,Math.max(0,seconds/track.duration))
  out.duration=track.duration
  out.sourceStart=track.sourceStart
  out.headDip=interpolate(track.headDown,u)*track.gain*RAD
  out.level=interpolate(track.level,u)*.01
  out.turn=interpolate(track.turn,u)*.01
  out.shoulder=interpolate(track.shoulder,u)*.01
  return out
}

export const wildPredatorTrackInfo=Object.freeze({
  lynxWalkPeriod:lynxWalk.period,
  foraging:Object.freeze({
    'red-fox':Object.freeze({duration:forage['red-fox'].duration,sourceStart:forage['red-fox'].sourceStart,
      sourceStep:forage['red-fox'].sourceStep,gain:forage['red-fox'].gain}),
    'brown-bear':Object.freeze({duration:forage['brown-bear'].duration,sourceStart:forage['brown-bear'].sourceStart,
      sourceStep:forage['brown-bear'].sourceStep,gain:forage['brown-bear'].gain}),
    raccoon:Object.freeze({duration:forage.raccoon.duration,sourceStart:forage.raccoon.sourceStart,
      sourceStep:forage.raccoon.sourceStep,gain:forage.raccoon.gain}),
  }),
})
