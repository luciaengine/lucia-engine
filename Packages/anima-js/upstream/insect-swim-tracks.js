import {clamp,mod,smooth,TAU} from './frame.js'
import {readTrack} from './stride-tracks.js'

const degree=Math.PI/180
// Gerris. Femur from the body axis, 56 to 121 degrees in a 61 ms thrust,
// then a 95 ms return. The eased ramp follows the mean of 12 strokes to
// within 1.5% of the range. Three strokes, then a glide, are authored.
export const skateStroke=Object.freeze({thrust:.061,cycle:.156,strokes:3,bout:1.25,laps:5,drag:.25})
export function skateFemur(time) {
  const {thrust,cycle,strokes}=skateStroke, u=time<strokes*cycle?mod(time,cycle):cycle
  return degree*(56.4+64.3*(smooth(0,thrust,u)-smooth(thrust,cycle,u)))
}
// Share of one bout's travel. Each thrust accelerates the body evenly while
// drag slows it with an exponential, so speed stays continuous.
function pushed(time) {
  const {thrust,drag}=skateStroke, t=clamp(time,0,thrust), gain=drag/thrust
  const v=gain*(1-Math.exp(-t/drag))
  return t/thrust-v+(time>thrust?v*(1-Math.exp((thrust-time)/drag)):0)
}
export function skateTravel(time) {
  const {strokes,cycle,bout}=skateStroke
  let now=0,all=0
  for(let i=0;i<strokes;i++) {
    now+=pushed(time-i*cycle)
    all+=pushed(bout-i*cycle)
  }
  return now/all
}

// Cybister hind femur in degrees, ten even phases of a 272 ms cycle. Chart
// anchors at 0, .29, .47 and .96; the samples between them are eased.
const femur=[[94],[109],[132],[144],[140],[134],[121],[106],[95],[89]]
export const dive=Object.freeze({cycle:.272,power:.47,speed:.0874})
export const diveFemur=u=>degree*readTrack(femur,mod(u,1),0,true)
// The tarsal joint folds most at phase .79. Zero through the power stroke.
export function diveFold(u) {
  const p=mod(u-dive.power,1)
  return p<1-dive.power?Math.sin(Math.PI*(p/(1-dive.power))**1.37)**2:0
}
// Time offset whose rate runs the published speed range, .65 to 1.48 of the
// mean, with its peak at 60% of the power stroke.
export function diveSurge(u) {
  const a=TAU*(u-.6*dive.power)
  return dive.cycle/TAU*(.41*Math.sin(a)+.0325*Math.sin(2*a))
}
