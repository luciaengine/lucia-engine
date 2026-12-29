import { Vector2, Vector3 } from 'three'
import { makeFrame, orient, offset, smooth, clamp, TAU } from './frame.js'
import { animalSpecies } from './animals.js'
import { makeBird } from './birds.js'
import { birdLegs,foldDigits } from './bird-legs.js'
import { makeMammal, suspendSmall } from './mammals.js'
import { animalActivity } from './ecology.js'
import { birdFlightTrack } from './bird-flight-tracks.js'
import { departure, departureSpan } from './wildlife-gaits.js'

// One encounter, in local metres. The caller owns population and time.
// Sample the prey trail again at contact so a late turn or a disappearing
// target can defeat the approach. Nothing depends on rendering a hit frame.
const sight=2.2, commit=5.64, strike=6, reach=0.027, range=1.38
const yes=()=>true
export const voleHunters=Object.freeze(['kestrel','buzzard','barn-owl'])
export function makeKestrelHunt({kestrel,vole,ground,site,preyPath,available=yes}={}) {
  if(kestrel?.key!=='kestrel') throw new TypeError('Expected a kestrel')
  return makeVoleHunt({predator:kestrel,vole,ground,site,preyPath,available})
}
export function makeVoleHunt({predator,vole,ground,site,preyPath,available=yes}={}) {
  if(!voleHunters.includes(predator?.key)||vole?.key!=='common-vole'||typeof ground?.sample!=='function'||
    typeof available!=='function'||(preyPath!=null&&typeof preyPath!=='function')){
    throw new TypeError('Expected a supported bird of prey, a common vole and a sampled ground surface')
  }
  const soaring=predator.key==='buzzard',owl=predator.key==='barn-owl'
  const span=departureSpan(predator.key)
  const flying=animalActivity(predator.key,site).active
  const foraging=animalActivity('common-vole',site).active
  const cover=site.cover??(site.biome==='hedgerow'?0.85:0.33)
  const trail=preyPath??((time,out)=>{
    const t=clamp(time,0,9)
    const dodge=smooth(commit,strike+0.20,t)*smooth(0.48,0.84,cover)
    return out.set(-0.19+0.037*t+0.107*smooth(4.55,5.45,t)+0.29*smooth(6.11,7.88,t),
      -0.024+0.014*Math.sin(1.47*t)-0.115*dodge)
  })
  const wingControl={glide:0,lift:0,nod:0,stroke:0,power:1}
  const track=birdFlightTrack(predator.key)
  const freq=(track?.wingbeatHz??animalSpecies[predator.key].beat)*TAU
  const extra=track?.hoverHz?(track.hoverHz-track.wingbeatHz)*TAU:0
  const heading=new Vector3(), oldForward=new Vector3(), shift=new Vector3(), contactOffset=new Vector3()
  const groundAt=makeFrame(),axes=makeFrame()
  const run=makeMammal({model:vole,ground,path:trail})
  const fly=makeBird({model:predator,ground,activity:'flight',wingControl})
  const solveLegs=birdLegs(predator)
  const hip=new Vector3().fromArray(predator.anchors.feet)
  const ankle=predator.foot-hip.y
  const grip=new Vector3(),local=new Vector3(),contact=new Vector3()
  const preyBack=Math.min(vole.span*0.134,-vole.foot*0.615)
  const aim=new Vector2(),sample=new Vector2(),centre=new Vector2(-0.54,0.08)
  const flightFrame={seconds:0},preyFrame={seconds:0}
  const result={predator:null,prey:null,state:'patrol',caught:false,grip,contact,missDistance:null,
    strikeTime:strike}
  function target(t,out) {
    trail(t,out)
    if(!Number.isFinite(out.x+out.y)) throw new RangeError('Expected a finite prey position')
    return out
  }
  // A flying bird follows the grade of the patch. Millimetre-scale bumps
  // still affect foot contact, while the flying frame remains steady.
  const leftFrame=makeFrame(),rightFrame=makeFrame(),dx=new Vector3(),dz=new Vector3()
  function flightSite(x,z,t){
    ground.sample(x,z,t,groundAt)
    const r=0.075
    ground.sample(x+r,z,t,rightFrame)
    ground.sample(x-r,z,t,leftFrame)
    dx.subVectors(rightFrame.position,leftFrame.position)
    ground.sample(x,z+r,t,rightFrame)
    ground.sample(x,z-r,t,leftFrame)
    dz.subVectors(rightFrame.position,leftFrame.position)
    groundAt.up.crossVectors(dz,dx).normalize()
    orient(groundAt,groundAt.up,dx)
  }
  return frame=>{
    if(!Number.isFinite(frame?.seconds)) throw new TypeError('Expected finite elapsed seconds')
    const t=flightFrame.seconds=Math.max(0,frame.seconds)
    const spotting=flying&&foraging&&t>=sight&&available(sight)&&
      target(sight,sample).distanceToSquared(centre)<=range*range
    const chase=spotting
    const lower=chase?smooth(owl?3.13:soaring?3.56:3.82,strike,t):0
    const brake=chase?smooth(5.21,5.91,t)*(1-smooth(6.17,6.78,t)):0
    const launch=chase?Math.max(0,t-strike-0.155):0
    const airborne=smooth(0,0.42,launch)
    const climb=smooth(0,2.38,launch)
    const coast=smooth(1.37,2.08,launch)*(0.5+0.5*Math.cos(launch*2.52))
    // Load the wings during the catch. Start the downstroke at push-off.
    // Limit the negative stroke until the tips can clear the meadow.
    const flare=chase?smooth(5.41,5.98,t)*(1-smooth(6.11,6.41,t)):0
    const recovery=chase?smooth(6.08,6.35,t)*(1-smooth(6.83,7.28,t)):0
    // Integral of a linear frequency change, with zero phase correction
    // left at strike. The hover gives way to a steadier approach.
    const transition=Math.max(0,4.16-t)
    const advance=transition<.76?transition*transition/1.52:transition-.38
    wingControl.stroke=freq*(t-strike-.155)+Math.PI/2-extra*advance
    wingControl.power=1+0.25*airborne*(1-climb)+0.18*recovery-0.58*flare
    const observe=chase?smooth(sight,3.55,t)*(1-smooth(4.91,5.91,t)):0
    // Flatten the last approach before the owl reaches for the vole.
    // The full recovery arc would skim the ground before the flare.
    const owlGlide=.556+.274*smooth(.28,.741,lower)
    wingControl.glide=(soaring?0.862:owl?owlGlide:chase?0.76*smooth(3.93,4.59,t):0.32)*
      (1-smooth(5.47,5.92,t)*Number(chase))+coast*(soaring?0.97:owl?0.78:0.68)
    wingControl.lift=0.54*brake+0.19*flare+0.08*recovery
    wingControl.nod=-0.52*observe-0.13*brake-0.13*airborne*(1-climb)
    const bird=result.predator=fly(flightFrame)
    bird.visible=flying
    const lock=Math.min(commit,t)
    target(lock,aim)
    target(Math.max(0,lock-0.07),sample)
    sample.sub(aim).multiplyScalar(-1/0.07).clampLength(0,0.48)
    aim.addScaledVector(sample,Math.min(strike-lock,strike-commit))
    // Keep the lunge within this local encounter. A fast prey path can
    // leave the patch after sighting, in which case the hunter falls short.
    aim.sub(centre).clampLength(0,range).add(centre)
    flightSite(aim.x,aim.y,strike)
    offset(contact,groundAt,0,preyBack-vole.foot,0)
    const ready=chase&&t>=strike&&available(commit)&&available(strike)
    preyFrame.seconds=ready?strike:t
    let mouse=run(preyFrame)
    const distance=ready?local.copy(mouse.position).addScaledVector(mouse.up,preyBack).distanceTo(contact):null
    const caught=result.caught=ready&&distance<=reach
    result.missDistance=distance
    if(ready&&!caught) {
      preyFrame.seconds=t
      mouse=run(preyFrame)
    }
    // Integrate an accelerating exit into a continuing banked turn. This
    // keeps forward speed at the end of the shot, even when scrubbing.
    const speed=(soaring?1.54:owl?1.18:1.32)*(caught?1:1+0.12*airborne)
    const arc=speed*departure(launch,span,true)
    const radius=soaring?2.45:1.91
    const turn=arc/radius
    const left=soaring?-0.81+0.344*Math.sin(t*0.68):owl?-0.93+0.48*smooth(0,4.16,t):
      -0.72+0.21*smooth(0,sight,t)+0.045*Math.sin(t*1.77)
    const x=left*(1-lower)+lower*aim.x
    const z=(0.088+(soaring?0.25*Math.cos(t*0.68):0.037*Math.sin(t*2.39)))*(1-lower)+lower*aim.y
    flightSite(x,z,t)
    // The departure uses the strike tangent plane. A tiny display globe
    // must not rotate a flying animal straight into its own horizon.
    heading.copy(groundAt.forward).multiplyScalar(Math.cos(turn)).addScaledVector(groundAt.across,-Math.sin(turn))
    orient(bird,groundAt.up,heading)
    bird.bank=0.059*Math.cos(2.46*t)*(1-lower)+airborne*(0.19+0.049*Math.sin(1.34*launch))
    const gather=chase?smooth(5.43,5.98,t)*(1-smooth(6.15,6.61,t)):0
    bird.pitch=(.112+(bird.strokePitch??0))*(1-lower)-0.686*Math.sin(lower*Math.PI)+0.12*gather+
      airborne*(0.274*(1-climb)+0.033+0.026*Math.cos(wingControl.stroke))
    orient(axes,bird.up,bird.forward,bird.bank,bird.pitch)
    const spread=chase?smooth(5.11,5.91,t):0
    const gear=-1.24*(1-spread)+0.265*brake-(caught?0.65:1.24)*smooth(6.36,7.85,t)
    const compress=chase?0.17*smooth(5.98,6.11,t)*(1-smooth(6.11,6.32,t)):0
    const gap=predator.anchors.width[0]*0.39*(1-spread)+vole.span*0.068*spread
    for(let i=0;i<2;i++){
      const toes=bird.transforms.feet[i]
      toes.makeRotationZ(gear).setPosition(hip.x,hip.y,(i?1:-1)*gap)
      if(solveLegs) {
        const m=toes.elements
        m[12]-=ankle*m[4]*compress
        m[13]-=ankle*m[5]*compress
        foldDigits(toes,predator.anchors,gear,caught?0:Math.max(1-spread,smooth(6.36,7.85,t)))
      }else toes.scale(shift.set(1,1-compress,1))
    }
    solveLegs?.(bird.transforms)
    local.set(0,ankle,0).applyMatrix4(bird.transforms.feet[0])
    // Use the midpoint between the talons as the grip. During takeoff
    // both animals share this one frame, including on an inverted globe.
    const pump=airborne*(1-wingControl.glide)
    const rising=0.53*(1-Math.exp(-3.2*launch))*smooth(0,0.23,launch)+
      0.39*climb+0.063*climb*Math.sin(1.77*launch)-0.012*pump*Math.sin(wingControl.stroke)
    const altitude=((soaring?0.976:owl?0.56:0.82)+0.014*Math.cos(t*10.15))*(1-lower)+
      (preyBack-vole.foot)*lower+rising
    offset(bird.position,groundAt,radius*Math.sin(turn),altitude,radius*(Math.cos(turn)-1))
    // Solve the body from the planted grip, then release the constraint
    // smoothly as the legs fold underneath the breast.
    shift.copy(axes.forward).multiplyScalar(local.x).addScaledVector(axes.up,local.y)
    const planted=lower*(1-airborne)
    bird.position.addScaledVector(shift,-planted)
      .addScaledVector(groundAt.up,-predator.foot*airborne)
      .addScaledVector(groundAt.forward,-hip.x*airborne)
    grip.copy(bird.position).addScaledVector(axes.forward,local.x).addScaledVector(axes.up,local.y)
    mouse.visible=foraging&&(caught||!!available(t))
    if(caught) {
      oldForward.copy(mouse.forward)
      contactOffset.copy(mouse.position).addScaledVector(mouse.up,preyBack).sub(contact)
      const relax=smooth(6.16,6.66,t)
      const swing=relax*(0.27*Math.exp(-1.32*launch)*Math.sin(9.8*launch)+0.044*Math.sin(wingControl.stroke-1.09))
      heading.copy(axes.forward).addScaledVector(axes.across,0.16+swing)
      orient(mouse,groundAt.up,oldForward.lerp(heading,relax))
      orient(mouse,mouse.up,mouse.forward,-0.13*relax,(-0.253*relax+swing))
      mouse.position.copy(grip).addScaledVector(mouse.up,-preyBack)
        .addScaledVector(contactOffset,1-smooth(6,6.17,t))
      suspendSmall(mouse,vole,relax,swing)
      mouse.seconds=t
      mouse.state='carried'
      mouse.action='Carried'
    } else if(chase&&t>4.5) {
      mouse.state='flee'
      mouse.action='Running to cover'
    }
    const state=!flying?'inactive':caught?'carry':!chase?'patrol':t>=strike?'miss':
      brake>0.6?'reach':lower>0?'dive':soaring||owl?'glide':'hover'
    bird.state=result.state=state
    bird.action=state==='hover'?'Watching the vole':state==='glide'?'Gliding in':state==='dive'?'Diving':state==='reach'?'Reaching':
      state==='carry'?'Carrying the vole':state==='miss'?'Missed approach':'Patrolling'
    result.prey=mouse
    return result
  }
}
