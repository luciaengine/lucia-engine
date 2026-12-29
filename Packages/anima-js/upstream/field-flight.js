import { Vector3 } from 'three'
import { clamp, makeFrame, mod, offset, orient, smooth, TAU } from './frame.js'
import { beeLift, beePitch, blueFold } from './insect-flight-tracks.js'

// Times and angular speeds are visual choices at garden scale. Each entry
// controls the entire circuit, closing pose, fore/hind lag and gliding.
function butterfly(period, reach, height, beat, arc, delay, rest, breathe, glide, weave) {
  return {period, reach, height, stroke:[beat,arc,delay,0],rest,breathe,glide,weave}
}
const circuits = {
  'small-white': butterfly(6.75,0.085,0.066,4.35,0.68,0.17,0.42,0.28,0.09,0.31),
  brimstone: butterfly(8.15,0.121,0.084,3.18,0.70,0.21,1.39,0.045,0.46,0.14),
  'orange-tip': butterfly(6.18,0.077,0.075,4.74,0.61,0.16,0.55,0.28,0.08,0.35),
  peacock: butterfly(7.84,0.118,0.079,3.36,0.72,0.19,0.19,0.14,0.50,0.17),
  'small-tortoiseshell': butterfly(6.08,0.105,0.076,4.45,0.74,0.17,0.18,0.13,0.26,0.32),
  'red-admiral': butterfly(6.81,0.142,0.094,5.75,0.68,0.20,0.22,0.17,0.28,0.16),
  'common-blue': butterfly(5.83,0.058,0.047,5.47,0.65,0.14,1.055,0.39,0.03,0.37),
  'meadow-brown': butterfly(7.42,0.087,0.046,3.76,0.75,0.23,1.03,0.32,0.38,0.28),
  'old-world-swallowtail': butterfly(8.54,0.168,0.117,3.24,0.72,0.22,0.27,0.17,0.86,0.12),
  'marbled-white': butterfly(7.43,0.092,0.063,3.62,0.65,0.18,0.64,0.38,0.21,0.23),
  comma: butterfly(6.55,0.104,0.095,4.09,0.78,0.20,1.31,0.13,0.29,0.32),
  'speckled-wood': butterfly(7.63,0.098,0.071,4.12,0.66,0.17,0.36,0.3,0.34,0.21),
  honeybee: {period:6.42,reach:0.087,height:0.047,stroke:[9.86,0.54,0.24,0.985],rest:0.16},
  'red-mason-bee': {period:5.86,reach:0.072,height:0.041,stroke:[10.26,0.56,0.17,1.06],rest:0.08},
  'house-fly': {period:5.57,reach:0.067,height:0.032,stroke:[10.77,0.42,0,0.33],rest:0.035},
}
const mix = (a,b,t) => a+(b-a)*t

// The flight portion straddles the clock wrap. Position, pitch and bank
// settle before the wing brakes. Reversing the clock discards event history.
function circuit({model,home,phase,flower,perch}, spec) {
  const butterfly = spec.glide != null, fly = model.key==='house-fly', mason = model.key==='red-mason-bee'
  const sample = fly ? perch : flower
  const pose = {...makeFrame(),phase,flight:1,stroke:spec.stroke,wingRoll:0,
    contact:new Vector3().fromArray(model.anchors.landing),wingAngle:0,wingSweep:0,probe:0,bank:0,pitch:0}
  const previous = makeFrame(), heading = new Vector3()
  const touch=fly?0.235:0.298, launch=fly?0.776:mason?0.684:0.712
  const free = 1-launch+touch, brake = (fly?0.14:butterfly?0.31:0.25)/spec.period
  let last=-Infinity,changed=-Infinity,present=null
  function visit(frame) {
    const {seconds:t,wind}=frame
    if (t<last) visit.reset()
    const target=sample(frame), source=target||home
    if (present!==null && present!==!!target) {
      changed=t
      previous.position.copy(pose.position)
      previous.forward.copy(pose.forward)
      previous.up.copy(pose.up)
      previous.flight=pose.flight
      previous.pitch=pose.pitch
      previous.bank=pose.bank
      previous.wingAngle=pose.wingAngle
      previous.wingSweep=pose.wingSweep
      previous.probe=pose.probe
    }
    present=!!target
    last=t
    const u=mod(t/spec.period+phase/TAU,1), q=clamp(mod(u-launch,1)/free)
    const seated=present && u>=touch && u<=launch
    const loose=seated?0:smooth(0,0.19,q)*(1-smooth(0.79,1,q))
    const turn=(fly?0.070:mason?0.054:butterfly?0.013:0.042)
    const progress=q+turn*Math.sin(TAU*2*q)
    const a=TAU*smooth(0,1,progress), s=Math.sin(a), c=Math.cos(a)
    const height=0.5*(1-c), arc=spec.reach
    // Bees brake close to the blossom. The fly makes a sharp lateral
    // departure. Butterflies alternate climbing flurries and gliding arcs.
    const weave=butterfly?spec.weave:fly?0.128:mason?0.175:0.094
    const wave=3*a+phase
    const long=arc*s*(1+0.09*c)
    const lateral=fly?0.42:butterfly?0.51:0.405
    const side=arc*((1-c)*lateral+weave*Math.sin(wave)*height*c*c)
    const bob=butterfly?0.0061*Math.sin(TAU*spec.stroke[0]*t+phase-0.42):0.0011*Math.sin(16*t+phase)
    const bee=!fly&&!butterfly
    const away=(u-launch)*spec.period/.321
    const lift=present&&bee&&away>0&&away<1?beePitch(away):0
    const rise=present&&bee&&away>0&&away<1?
      loose+.52*(beeLift(away)-loose)*Math.sin(Math.PI*away)**2:loose
    const elevation=spec.height*(height*0.68+rise*0.48)+bob*loose
    offset(pose.position,source,long,elevation,side)
    if (wind) {
      const sway=loose*(butterfly?0.004:0.0018)*Math.sin(2.9*t+phase)
      pose.position.addScaledVector(wind,sway).addScaledVector(source.up,-sway*source.up.dot(wind))
    }
    const dx=c+0.09*Math.cos(2*a)
    // Keep the head aimed along the path through short side slips.
    const dz=lateral*s+0.32*weave*(3*Math.cos(wave)*height*c*c+Math.sin(wave)*s*c*(c*0.5-2*height))
    heading.copy(source.forward).multiplyScalar(dx).addScaledVector(source.across,dz)
    pose.up.copy(source.up)
    const active=present?1-smooth(touch,touch+brake,u)*(1-smooth(launch-brake,launch,u)):1
    const glide=butterfly?loose*spec.glide*smooth(0.21,0.94,Math.cos(2*a+phase+0.48)):0
    const bask=model.key==='common-blue'?blueFold((u-touch-brake)/(launch-touch-2*brake)):
      butterfly?spec.rest+spec.breathe*Math.sin(t*(.78+.2*spec.stroke[0])+phase):spec.rest
    pose.pitch=loose*(0.19*s+(butterfly?0.086:0.04)*Math.sin(wave))+(mason?.446:.553)*lift
    pose.bank=loose*(0.13+0.17*Math.sin(a+0.61)+0.4*weave*Math.cos(wave))
    pose.flight=active*(1-glide)
    pose.wingAngle=mix(bask,butterfly?0.39-0.26*glide:0.09,active)
    pose.wingSweep=active*(butterfly?0.066+0.052*c:fly?0.73:mason?0.33:0.22)
    pose.probe=present?smooth(touch+0.012,touch+brake+0.023,u)*(1-smooth(launch-brake-0.016,launch-0.005,u)):0
    if (!present) {
      const angle=2.84*t+phase
      offset(pose.position,home,-arc*0.76+arc*0.38*Math.sin(angle),0.065+spec.height*0.52+0.012*Math.cos(2*angle),0.044*Math.cos(angle))
      heading.copy(home.forward).multiplyScalar(Math.cos(angle)).addScaledVector(home.across,-Math.sin(angle))
      pose.bank=0.18*Math.sin(angle)
      pose.pitch=0.065*Math.cos(2*angle)
    }
    const elapsed=t-changed, blend=smooth(0,present?1.13:0.68,elapsed)
    if (blend<1) {
      const spin=present ? smooth(0.72,1,blend) : 1
      pose.position.lerpVectors(previous.position,pose.position,blend)
        .addScaledVector(previous.up,Math.sin(Math.PI*blend)*(present?0.045:0.038))
      pose.up.lerpVectors(previous.up,source.up,blend)
      if (pose.up.lengthSq()<1e-10) pose.up.copy(source.up)
      heading.lerpVectors(previous.forward,heading,blend)
      pose.pitch=mix(previous.pitch,pose.pitch,blend)
      pose.bank=mix(previous.bank,pose.bank,blend)
      const brakeIn=smooth(0,0.13,elapsed)
      pose.flight=present?mix(mix(previous.flight,1,brakeIn),pose.flight,spin):mix(previous.flight,pose.flight,brakeIn)
      pose.wingAngle=mix(previous.wingAngle,pose.wingAngle,present?blend:brakeIn)
      pose.wingSweep=mix(previous.wingSweep,pose.wingSweep,present?blend:brakeIn)
      pose.probe=mix(previous.probe,pose.probe,present?spin:brakeIn)
    }
    orient(pose,pose.up,heading)
    pose.landed=seated && blend===1
    pose.seconds=t
    pose.state=!present?'escape':pose.landed?'landed':u<0.5?'approach':'takeoff'
    pose.action=!present?'Departing':blend<1?'Returning':pose.landed?
      active>0.01?(u<0.5?'Braking':'Opening wings'):fly?'Resting':butterfly&&bask>1.17?'Wings folded':
      butterfly&&bask<0.28?'Basking':'Feeding':
      glide>0.47?'Gliding':fly?'Darting':u<0.5?'Approach':'Takeoff'
    return pose
  }
  visit.reset=()=>{last=changed=-Infinity;present=null}
  return visit
}

function hornet({home,perch,phase}) {
  const pose={...makeFrame(),phase,flight:1,stroke:[8.62,0.46,0.26,0.44],
    wingAngle:0.13,wingSweep:0.26,wingRoll:0,state:'patrol'}
  const heading=new Vector3()
  return frame=>{
    const t=frame.seconds,a=TAU*t/4.62+phase
    const theta=a+0.36*Math.sin(2*a), s=Math.sin(theta), c=Math.cos(theta)
    const socket=perch?.(frame)||home
    // The local tangent is the derivative of the patrol, even through
    // the two slower inspection turns at either end of the run.
    offset(pose.position,socket,0.19*s,0.092+0.028*Math.cos(2*theta)+0.006*Math.sin(5*theta),0.066*c*(1+0.21*s))
    if (frame.wind) pose.position.addScaledVector(frame.wind,0.0025*Math.sin(2*t+phase))
    heading.copy(socket.forward).multiplyScalar(0.19*c)
      .addScaledVector(socket.across,0.066*(-s+0.21*Math.cos(2*theta)))
    orient(pose,socket.up,heading)
    pose.seconds=t
    pose.bank=-0.14-0.32*s*s
    pose.pitch=clamp((-0.056*Math.sin(2*theta)+0.03*Math.cos(5*theta))/heading.length()*0.43,-0.27,0.27)
    pose.action=Math.abs(c)<0.31?'Inspecting':'Patrolling'
    return pose
  }
}
export function localFlight(options) {
  const {key}=options.model
  if (key==='european-hornet') return hornet(options)
  return circuits[key] ? circuit(options,circuits[key]) : null
}
