import { Vector2, Vector3 } from 'three'
import { clamp, makeFrame, mod, offset, orient, smooth, TAU } from './frame.js'
import { insectStrideProfile, sampleInsectStrideTrack } from './insect-stride-tracks.js'
import { cruise, insectLeap, pushPitch, tuckLegs, turnOver } from './insect-leap-tracks.js'
import { skateFemur, skateStroke, skateTravel } from './insect-swim-tracks.js'

// A stride advances the body along a chart. The gait clock comes to rest
// in double support. This keeps all six feet still during a pause.
function route(period,steps,stops,rest,x,z,weave,lift,duty) {
  return {period,steps,stops,rest,x,z,weave,lift,duty}
}
const routes = {
  ladybird: route(10.2,32,4,0.18,0.012,0.0017,0,0.00046,0.65),
  'rose-chafer': route(11.9,24,3,0.26,0.013,0.0026,0,0.00073,0.66),
  'european-stag': route(14.8,36,3,0.12,0.067,0.047,0.09,0.0031,0.69),
  firebug: route(9.8,40,4,0.21,0.019,0.012,0.094,0.00058,0.64),
  'garden-ant': route(5.85,30,3,0.094,0.011,0.0038,0.28,0.00029,0.61),
  'common-earwig': route(10.3,42,3,0.24,0.024,0.014,0.122,0.00075,0.61),
  earwig: route(8.6,32,4,0.18,0.038,0.021,0.14,0.0012,0.62),
  cockroach: route(8.25,36,3,0.28,0.041,0.011,0.068,0.00065,0.58),
}

function footprint(out,x,z,yaw,foot) {
  if (foot) {
    const c=Math.cos(yaw), s=Math.sin(yaw)
    x+=c*foot.x-s*foot.z
    z+=s*foot.x+c*foot.z
  }
  out.set(x,z)
  return yaw
}

function path(spec,step,out,foot) {
  const a=TAU*step/spec.steps, s=Math.sin(a), c=Math.cos(a)
  // Flatten the extremes of the leaf path so turns happen in place on
  // a narrow supporting surface. The travel tangent always points forward.
  if (!spec.weave) {
    const e=spec.z/spec.x
    const yaw=Math.atan2(e*s,c*(e+1.5*c*c))
    return footprint(out,spec.x*s*(e+1.5-0.5*s*s),-spec.z*c,yaw,foot)
  }
  const b=2*a+0.38, k=spec.weave
  const x=spec.x*(s+0.21*k*Math.sin(3*a))
  const z=spec.z*(-c+k*Math.sin(b))
  const yaw=Math.atan2(spec.z*(s+2*k*Math.cos(b)),spec.x*(c+0.63*k*Math.cos(3*a)))
  return footprint(out,x,z,yaw,foot)
}

function pathLength(spec) {
  const point=new Vector2(), first=new Vector2(), last=new Vector2()
  const samples=256
  path(spec,0,first)
  last.copy(first)
  let length=0
  for(let i=1;i<=samples;i++) {
    path(spec,spec.steps*i/samples,point)
    length+=point.distanceTo(last)
    last.copy(point)
  }
  return length
}

function measuredRoute(base,profile,model) {
  const spec={...base}
  let stepLength=pathLength(spec)/spec.steps
  if(Number.isFinite(profile.strideBodyLengths)&&model.span>0) {
    const loopLength=stepLength*spec.steps
    stepLength=profile.strideBodyLengths*model.span
    const steps=Math.max(spec.stops,Math.round(loopLength/stepLength/spec.stops)*spec.stops)
    const scale=steps*stepLength/loopLength
    spec.steps=steps
    spec.x*=scale
    spec.z*=scale
  }
  spec.period=profile.cycleSeconds*spec.steps/(1-spec.rest)
  spec.lift=stepLength*profile.clearanceStrideRatio
  return spec
}

// Hops lie on chords of a circle. Between them the insect turns in place
// or walks a cubic that meets the headings of both chords.
function hopRoute(key) {
  const leap=insectLeap(key)
  if(!leap)return null
  const {radius:r,turn,arc,time,length}=leap
  const spec={...leap,advance:turn+arc,launch:4*leap.height/time,run:length/time,from:.61,to:2.95}
  if(arc) {
    const point=new Vector2(),last=new Vector2()
    spec.reach=r*2*Math.sin(arc/2)*.38
    spec.steps=1
    hopStep(spec,0,0,last)
    let distance=0
    for(let i=1;i<=64;i++) {
      hopStep(spec,0,i/64,point,null,i/64)
      distance+=point.distanceTo(last)
      last.copy(point)
    }
    spec.steps=Math.max(3,Math.round(distance/spec.stride+.7))
    spec.from=time+.42
    spec.to=spec.from+(spec.steps+1)/spec.rate
    spec.period=spec.to+spec.pause
  }
  return spec
}

// The first and last third of a step hold still, so all feet can settle
// on the footprints used by the hop.
function hopStep(spec,index,step,out,foot,along) {
  const {radius:r,turn,arc,advance,steps,reach}=spec, a=index*advance+turn
  if(!arc)return footprint(out,r*Math.sin(a),-r*Math.cos(a),a+turn*(smooth(.35,steps-.35,step)-.5),foot)
  const u=along??cruise((step-.35)/(steps-.7),.8/steps), v=1-u, b=a+arc
  const h=a-.5*turn, k=b+.5*turn, c1=reach*Math.cos(h), s1=reach*Math.sin(h), c2=reach*Math.cos(k), s2=reach*Math.sin(k)
  const x0=r*Math.sin(a), z0=-r*Math.cos(a), dx=r*Math.sin(b)-x0, dz=-r*Math.cos(b)-z0
  const f=3*v*v*u, g=3*v*u*u, e=g+u*u*u
  const p=3*v*(1-3*u), q=3*u*(2-3*u), w=6*u*v
  return footprint(out,x0+f*c1+e*dx-g*c2,z0+f*s1+e*dz-g*s2,
    Math.atan2(p*s1+w*dz-q*s2,p*c1+w*dx-q*c2),foot)
}

function hop(pose,spec,t,phase) {
  const {period,time,push,trail,dip=0,steps,from,to,launch,run,heel,flip,release}=spec
  const cycle=(t-1.04)/period+phase/TAU
  const index=Math.floor(cycle), elapsed=(cycle-index)*period
  const left=period-elapsed, since=elapsed-time, q=clamp(elapsed/time)
  pose.leapIndex=index
  pose.airTime=q
  pose.surge=pose.shift=pose.bank=pose.pitch=pose.rise=pose.loose=pose.tuck=0
  pose.hinge=heel==null?0:1
  if(since<0) {
    const angle=index*spec.advance
    pose.state='jump'
    pose.action='Jumping'
    pose.rise=.5*9.81*elapsed*(time-elapsed)
    if(flip) {
      pose.bank=Math.PI*(1+3*q)
      pose.pitch=TAU*q
      pose.shift=turnOver(0)*.9*spec.girth*(1-q)
      pose.tuck=1-smooth(.7,.97,q)
    } else pose.pitch=elapsed<trail?pushPitch(spec,(push+elapsed)/(push+trail)):
      release*(1-smooth(trail,.87*time,elapsed))
    pose.hinge*=1-smooth(0,.42,q)
    for(const foot of pose.feet) {
      foot.planted=false
      foot.lift=pose.rise+.0028*Math.sin(Math.PI*q)
    }
    return angle+.5*spec.turn
  }
  // Touchdown carries the body on by the speed of the arc.
  if(dip) {
    const fade=dip*Math.E/launch, sink=since*Math.exp(-since/fade)
    pose.rise=-launch*sink
    pose.surge=run*sink
    if(flip) {
      const spin=since*Math.exp(-since/.007)
      pose.pitch=TAU/time*spin
      pose.bank=1.5*TAU/time*spin
    }
  }
  if(!flip)pose.pitch-=.045*since/.026*Math.exp(1-since/.026)
  const step=steps*(spec.arc?cruise((elapsed-from)/(to-from),1/(steps+1)):smooth(from,to,elapsed))
  const yaw=hopStep(spec,index,step,pose.uv)
  pose.state='walk'
  pose.action=step>0&&step<steps?spec.arc?'Walking':'Turning':'Resting'
  if(flip) {
    const roll=turnOver(left)
    pose.tuck=pose.loose=tuckLegs(left)
    pose.bank+=roll
    pose.shift=roll*.9*spec.girth
    if(pose.tuck)pose.action=roll<Math.PI?'Turning over':'Latched'
  } else {
    const down=left>push?smooth(-push-.33,-push,-left):1
    if(down)pose.action=left>push?'Crouching':'Pushing off'
    if(left>push)pose.pitch+=spec.load*down
    else {
      pose.pitch+=pushPitch(spec,(push-left)/(push+trail))
      if(heel!=null)pose.loose=smooth(-push,-.35*push,-left)
    }
    const coil=down*(left>push?1:1-(1-left/push)**4)
    pose.rise-=dip*coil
    pose.surge-=dip*.45*coil
  }
  for(const foot of pose.feet) {
    const u=mod(step+.5*foot.tripod+.05,1), lock=step+.5*spec.duty-u
    hopStep(spec,index,lock,foot.uv,foot)
    foot.planted=u<spec.duty
    foot.lift=0
    if(!foot.planted) {
      const swing=(u-spec.duty)/(1-spec.duty)
      hopStep(spec,index,lock+1,pose.next,foot)
      foot.uv.lerp(pose.next,smooth(0,1,swing))
      foot.lift=(spec.arc?.13*spec.stride:.0015)*Math.sin(Math.PI*swing)**2
    }
    if(pose.loose)foot.planted=false
  }
  return yaw
}

// Three strokes of the middle pair, then a glide. The toe leads the femur
// slightly because the leg stays nearly straight under load.
function skate(pose,t,phase) {
  const {thrust,cycle,strokes,bout,laps}=skateStroke
  const clock=t/bout+phase/TAU, n=Math.floor(clock), u=(clock-n)*bout
  const a=TAU*(n+skateTravel(u))/laps+phase
  const s=Math.sin(a), c=Math.cos(a), b=2*a-0.27
  const x=0.084*s, z=-0.049*c+0.012*Math.sin(b)
  const yaw=footprint(pose.uv,x,z,Math.atan2(0.049*s+0.024*Math.cos(b),0.084*c))
  pose.state='skimming'
  pose.action=u<strokes*cycle&&mod(u,cycle)<thrust?'Rowing':'Gliding'
  pose.rise=0
  const sweep=skateFemur(u)+.1
  for (const foot of pose.feet) {
    if(foot.row===1) {
      const {hip,length}=foot
      pose.local.x=hip.x+length*Math.cos(sweep)
      pose.local.z=hip.z+Math.sign(foot.z)*length*Math.sin(sweep)
      footprint(foot.uv,x,z,yaw,pose.local)
    } else footprint(foot.uv,x,z,yaw,foot)
    foot.planted=true
    foot.lift=0
  }
  return yaw
}

function stride(pose,spec,t,phase,fast,profile,profileKey,trackSample) {
  const clock=(t/spec.period+phase/TAU)*spec.stops, progress=mod(clock,1)
  const u=clamp(progress/(1-spec.rest))
  const step=(Math.floor(clock)+smooth(0,1,u))*spec.steps/spec.stops
  const yaw=path(spec,step,pose.uv)
  pose.state=fast?'scurry':'walk'
  pose.action=u===1?'Pausing':fast?'Running':'Walking'
  pose.rise=spec.lift*0.085*Math.sin(2*TAU*step)*Math.sin(Math.PI*u)
  for (let i=0;i<pose.feet.length;i++) {
    const foot=pose.feet[i]
    let beat,duty,planted,swing,lift
    if(profile) {
      sampleInsectStrideTrack(profileKey,step+(profile.pausePhase??0),i,trackSample)
      beat=trackSample.phase
      duty=trackSample.duty
      planted=trackSample.planted
      swing=trackSample.swing
      lift=trackSample.lift
    } else {
      beat=mod(step+0.5*foot.tripod+0.035,1)
      duty=spec.duty
      planted=beat<duty
    }
    const anchor=step+duty*0.5-beat
    path(spec,anchor,foot.uv,foot)
    foot.planted=planted
    foot.lift=0
    if (!foot.planted) {
      if(!profile)swing=(beat-duty)/(1-duty)
      path(spec,anchor+1,pose.next,foot)
      foot.uv.lerp(pose.next,profile?swing:smooth(0,1,swing))
      foot.lift=spec.lift*(profile?lift:Math.sin(Math.PI*swing)**2)
    }
  }
  return yaw
}

export function fieldWalk({model,ground,water,perch,perchSurface,phase}) {
  const profile=insectStrideProfile(model.key)
  const route=routes[model.key]
  const spec=route&&profile?measuredRoute(route,profile,model):route
  const hops=hopRoute(model.key)
  const leaf=model.motion==='leaf', surface=model.motion==='skate'
  const fast=model.motion==='scurry'||model.motion==='trail'
  const base=makeFrame(), sample=makeFrame(), heading=new Vector3(), support=new Vector3()
  const landing=makeFrame(), body=makeFrame(), guide=new Vector3(), target=new Vector3()
  const trackSample={}
  const pose={...makeFrame(),phase,flight:0,bank:0,pitch:0,glow:0,
    uv:new Vector2(),next:new Vector2(),local:{x:0,z:0}}
  const fronts=model.feet.map(foot=>foot[0]).sort((a,b)=>b-a)
  pose.feet=model.feet.map(([x,y,z],i)=>{
    const joint=model.joints?.[i], row=joint?.row??fronts.indexOf(x)>>1
    const hip=model.parts?.find(p=>p.limb===i)?.pivot
    // An articulated middle leg rows with its segments nearly straight.
    const straight=joint&&surface?guide.fromArray(joint.knee).distanceTo(hip)+
      guide.distanceTo(target.fromArray(joint.ankle))+.93*target.distanceTo(guide.set(x,y,z)):hip&&Math.hypot(x-hip.x,z-hip.z)
    return {x,y,z,row,hip,length:straight,tripod:(row+Number(z>0))%2,
      position:new Vector3(),start:new Vector3(),up:new Vector3(),uv:new Vector2(),planted:true,lift:0}
  })
  const site=leaf?perchSurface:surface?water:ground
  let socket=null
  function at(uv,t,out) {
    if(site) site.sample(uv.x,uv.y,t,out)
    else {
      offset(out.position,socket,uv.x,0,uv.y)
      out.forward.copy(socket.forward)
      out.up.copy(socket.up)
      out.across.copy(socket.across)
    }
  }
  // Apply crouch, roll and pitch to the supported trunk. Fused hind legs
  // pivot about their own toes instead of sinking through the ground.
  function place() {
    const {surge,shift,hinge,pitch}=pose
    pose.position.addScaledVector(pose.forward,surge).addScaledVector(pose.across,shift)
    if(hinge) {
      const c=1-Math.cos(pitch), s=Math.sin(pitch), {heel}=hops
      pose.position.addScaledVector(pose.forward,hinge*(heel*c+model.foot*s))
        .addScaledVector(pose.up,hinge*(model.foot*c-heel*s))
    }
    orient(body,pose.up,pose.forward,pose.bank,pitch)
    body.position.copy(pose.position)
  }
  // Toe target in the trunk frame. A tucked leg keeps its length and lies
  // back along the underside.
  function aim(f,dx=0,dy=0) {
    offset(target,body,f.x+dx,f.y+dy,f.z)
    if(!pose.tuck)return
    const {hip}=f, l=Math.hypot(f.x-hip.x,f.y-hip.y,f.z-hip.z)
    offset(support,body,hip.x-.86*l,hip.y-.4*l,hip.z*(1+.3*l/Math.abs(hip.z)))
    target.lerp(support,pose.tuck)
  }
  // Interpolate the two supports, then add a ballistic arc in the local
  // up direction. A bump below a flying animal must not steer its feet.
  function leap(t,yaw) {
    const q=pose.airTime, index=pose.leapIndex, uv=pose.next
    for (let k=0;k<2;k++) {
      const end=k?landing:base
      hopStep(hops,index+k-1,k?0:hops.steps,uv)
      at(uv,t,end)
      let rise=0
      for (const foot of pose.feet) {
        hopStep(hops,index+k-1,k?0:hops.steps,uv,foot)
        at(uv,t,sample)
        if (k) foot.position.lerp(sample.position,q)
        else {
          foot.position.copy(sample.position)
          foot.start.copy(sample.position)
        }
        rise+=support.subVectors(sample.position,end.position).dot(end.up)
      }
      const limit=Math.abs(model.foot)*0.25
      end.position.addScaledVector(end.up,-model.foot+clamp(rise/pose.feet.length,-limit,limit))
    }
    guide.lerpVectors(base.up,landing.up,0.5).normalize()
    pose.position.lerpVectors(base.position,landing.position,q).addScaledVector(guide,pose.rise)
    heading.copy(base.forward).lerp(landing.forward,q).multiplyScalar(Math.cos(yaw))
      .addScaledVector(base.across,(1-q)*Math.sin(yaw)).addScaledVector(landing.across,q*Math.sin(yaw))
    orient(pose,support.lerpVectors(base.up,landing.up,q),heading)
    place()
    const {heel,flip,trail,time}=hops, elapsed=q*time
    const down=1-smooth(flip?.985:.81,1,q), lift=smooth(0,.19,q)*down
    const tuck=heel==null&&!flip?lift:down
    const swept=smooth(.02,.1,q)*(1-smooth(.2,.62,q)), scale=Math.abs(model.foot)/.01
    const drag=trail?1-smooth(.8*trail,1.5*trail,elapsed):0
    for (const f of pose.feet) {
      const hind=f.row===2
      aim(f,scale*(hind?(model.joints?-.012:-.003)*swept:.0014*(lift-3*swept)),scale*(.0024*lift-(hind?.003*swept:0)))
      support.copy(f.position).addScaledVector(guide,pose.rise).lerp(target,hind&&trail?down:tuck)
      if(hind&&drag)f.position.lerpVectors(support,f.start,drag)
      else f.position.copy(support)
      f.up.copy(body.up)
    }
    return pose
  }
  return frame=>{
    if (leaf && !(socket=perch(frame))) return null
    const t=pose.seconds=frame.seconds
    const yaw=surface?skate(pose,t,phase):spec?stride(pose,spec,t,phase,fast,profile,model.key,trackSample):hop(pose,hops,t,phase)
    if (pose.state==='jump') return leap(t,yaw)
    at(pose.uv,t,base)
    if (leaf && site) orient(base,socket.up,socket.forward)
    heading.copy(base.forward).multiplyScalar(Math.cos(yaw)).addScaledVector(base.across,Math.sin(yaw))
    orient(pose,base.up,heading)
    let rise=0
    for (const foot of pose.feet) {
      at(foot.uv,t,sample)
      foot.position.copy(sample.position).addScaledVector(sample.up,foot.lift)
      foot.up.copy(sample.up)
      rise+=support.subVectors(sample.position,base.position).dot(base.up)
    }
    const limit=Math.abs(model.foot)*0.25
    pose.position.copy(base.position).addScaledVector(base.up,-model.foot+pose.rise+clamp(rise/pose.feet.length,-limit,limit))
    if(hops) {
      if(hops.flip) {
        const a=pose.bank
        pose.position.addScaledVector(base.up,Math.hypot(model.foot*Math.cos(a),hops.girth*Math.sin(a))+model.foot)
      }
      place()
      if(pose.loose)for(const foot of pose.feet) {
        aim(foot)
        foot.position.lerp(target,pose.loose)
        foot.up.copy(body.up)
      }
    }
    return pose
  }
}
