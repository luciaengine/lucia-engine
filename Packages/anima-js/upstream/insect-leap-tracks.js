import {clamp,smooth} from './frame.js'

// Hop height and length set the ballistic arc. `push` is the leg stroke
// before take-off and `trail` its remainder, with hind toes still down.
// Walks give cycles per second and metres per stride. Their stance share
// is inferred, as are the hop sizes and pauses chosen for a garden.
const degree=Math.PI/180
function leap(height,length,turn,push,trail,load,release,extra) {
  return Object.freeze({height,length,turn,push,trail,load:load*degree,release:release*degree,
    time:2*Math.sqrt(2*height/9.81),radius:length/(2*Math.sin(turn/2)),duty:.62,...extra})
}
const quarter=Math.PI/2, side=80*degree
const leaps={
  // Locusta, 1000 fps: a 37 ms push from -2 to 19 degrees. `heel` marks hind
  // toes that belong to the body mesh and act as the hinge of the push.
  locust:leap(.10,.12,side,.037,0,-2,19,{heel:-.009,pause:2.3,arc:side,rate:4,stride:.0105}),
  cricket:leap(.04,.052,side*.6,.037,0,-2,19,{heel:-.011,pause:1.4,arc:side*2.2,rate:3.69,stride:.0082}),
  katydid:leap(.066,.105,quarter,.037,0,-2,19,{heel:-.031,pause:2.1,arc:quarter,rate:3,stride:.0115}),
  'great-green':leap(.066,.074*Math.SQRT2,quarter,.016,.021,-2,19,{dip:.003,arc:0,period:5.21,steps:12}),
  // Treehopper: 4 ms from the first hind-leg movement, shallow launch.
  treehopper:leap(.0065,.085,side,.004,0,0,12,{dip:.0003,pause:1.9,arc:side*.4,rate:3.5,stride:.0024}),
  // Elaterid: up from its back, one full pitch and one and a half rolls.
  'click-beetle':leap(.0766,.036,side*.5,.00092,0,0,0,{dip:.0003,pause:2.5,arc:side*1.8,rate:3.3,stride:.0046,
    flip:true,girth:.0058}),
}
export const insectLeap=key=>leaps[key]??null

// Trunk pitch through the push. The square follows eight landmarks of the
// locust take-off to within 2.6 degrees.
export const pushPitch=(spec,u)=>spec.load+(spec.release-spec.load)*clamp(u)**2

// Even travel with parabolic ends, covering a fraction r of the time each.
export function cruise(u,r) {
  u=clamp(u)
  return u<r?u*u/(2*r*(1-r)):u>1-r?1-(1-u)**2/(2*r*(1-r)):(u-.5*r)/(1-r)
}

// Click beetle before take-off: tuck, turn over, then hold the latch for
// longer than the published 0.69 s of loading. Seconds before take-off.
export const turnOver=s=>Math.PI*smooth(-1.72,-1.24,-s)
export const tuckLegs=s=>smooth(-1.86,-1.52,-s)
