// Prints of small birds on ground, twig and trunk. The feet are solved in
// the world, then expressed in the moving body. The body never carries a
// loaded foot along.
import { Matrix4, Quaternion, Vector3 } from 'three'
import { clamp, makeFrame, orient, smooth } from './frame.js'
import { hopFoot, launchLift, sampleHitch, sampleHop, settle, flex } from './bird-hops.js'

const {cos,sin,hypot,max,min}=Math

export function makeBirdContacts({model,gait,sample,bark}) {
  const {feet:[x0,y0],width:[az],digit:[toe],ball:[,ball]}=model.anchors
  const leg=-ball,sole=y0-model.foot,heel=.61*toe
  const part=id=>model.parts.find(p=>p.part===id)
  const tail=part('tail'),tip=new Vector3(),edge=tail.geo.attributes.position
  for(let i=0;i<edge.count;i++)if(edge.getX(i)<tip.x)tip.fromBufferAttribute(edge,i)
  const tailLength=-tip.x,socket=tail.pivot
  // Standing distance from the bark, tilt and tail prop at the grip.
  const tilt=gait.tail?.07:-.03,prop=gait.tail?.5:0
  const stand=gait.tail?tailLength*sin(prop)-socket.y*cos(tilt)-socket.x*sin(tilt):-.88*model.foot
  const brace=socket.x*cos(tilt)-socket.y*sin(tilt)-tailLength*cos(prop)
  const reach=.31*gait.hitch
  const body={x:0,z:0,rise:0,pitch:0,heading:0},step={},climb={}
  const F=makeFrame(),frame=makeFrame(),place={x:0,z:0,y:0}
  const A=new Matrix4(),B=new Matrix4(),W=new Matrix4(),inverse=new Matrix4(),turn=new Matrix4()
  const p=new Vector3(),q=new Vector3(),v=new Vector3(),one=new Vector3(1,1,1)
  const a=new Quaternion(),b=new Quaternion(),c=new Quaternion(),scale=new Vector3()
  const held=[new Matrix4(),new Matrix4()],shift=[new Vector3(),new Vector3()],before=[new Vector3(),new Vector3()]
  let heldAt=-Infinity,walked=null,last=-Infinity,shiftAt=-Infinity

  // Roll around the long toe while pushing off and around the hallux at
  // touchdown. Neither contact point moves over the ground.
  function rolled(out,origin,roll,along=0) {
    const c=cos(roll),s=sin(roll),edge=roll<0?toe:-heel
    const x=edge-edge*c-sole*s+along,y=sole*c-edge*s
    out.makeBasis(origin.forward,origin.up,origin.across)
    if(roll)out.multiply(turn.makeRotationZ(roll))
    return out.setPosition(p.copy(origin.position).addScaledVector(origin.forward,x).addScaledVector(origin.up,y))
  }
  function print(out,x,z,y,heading,side,roll,t,along=0) {
    const c=cos(heading),s=sin(heading),w=(side?1:-1)*az*.334
    place.x=x+x0*c-w*s+along*c;place.z=z+x0*s+w*c+along*s;place.y=y
    sample(place,t,F)
    q.copy(F.forward).multiplyScalar(c).addScaledVector(F.across,s)
    F.position.addScaledVector(F.up,y)
    orient(F,F.up,q)
    return rolled(out,F,roll)
  }
  function travel(out,from,to,k,lift,up) {
    p.setFromMatrixPosition(from).lerp(q.setFromMatrixPosition(to),k).addScaledVector(up,lift)
    a.setFromRotationMatrix(from).slerp(b.setFromRotationMatrix(to),k)
    return out.compose(p,a,one)
  }
  function mix(out,from,to,k) {
    from.decompose(p,a,scale)
    to.decompose(q,b,v)
    // Folded toes point backwards, close to half a turn from the print.
    // Always swing them down and forward. The short way would flip sides.
    c.copy(b).invert().multiply(a)
    if(c.w<0)c.set(-c.x,-c.y,-c.z,-c.w)
    if(2*Math.atan2(c.z,c.w)>1.05)c.set(-c.x,-c.y,-c.z,-c.w)
    const half=Math.acos(clamp(c.w,-1,1)),s=sin(half),r=(1-k)*half,g=s>1e-5?sin(r)/s:1-k
    a.copy(b).multiply(c.set(c.x*g,c.y*g,c.z*g,cos(r)))
    return out.compose(p.lerp(q,k),a,scale.lerp(v,k))
  }
  function rig(pose) {
    orient(frame,pose.up,pose.forward,pose.bank,pose.pitch)
    return inverse.makeBasis(frame.forward,frame.up,frame.across).setPosition(pose.position).invert()
  }
  const flying=(o,now)=>{
    const {launch,touch}=o
    if(launch&&now>=launch.at-.079&&!(touch&&touch.at>=launch.at&&now>=touch.at))return true
    return !launch&&o.aloft
  }
  /** Evaluate the root between two simulation ticks. */
  function locate(o,actor,now) {
    o.x=actor.x;o.z=actor.z;o.y=actor.y;o.heading=actor.heading
    body.rise=body.pitch=0
    let hop=actor.hop,previous=actor.recentHop
    if(!hop||previous&&now<previous.land){hop=previous;previous=null}
    body.hop=hop;body.last=previous
    if(!hop)return
    const strike=actor.attack??actor.recentStrike
    sampleHop(body,hop,previous,gait,now)
    const moved=strike&&strike.start>=hop.land
    o.x=body.x+(moved?actor.x-hop.tx:0)
    o.z=body.z+(moved?actor.z-hop.tz:0)
    o.heading=moved?actor.heading:body.heading
  }
  const lifting=(actor,now)=>actor.launch&&now>=actor.launch.at-gait.brace&&
    !(actor.touch?.at>=actor.launch.at&&now>=actor.touch.at)
  /** Two-footed contact, twig, take-off and landing. */
  function ground(pose,base,o,actor,now,open,unfold,walking) {
    const {launch,touch}=actor,feet=pose.transforms.feet
    const push=lifting(actor,now)?launch:null
    const left=push?push.at-now:0
    const hop=!push&&!open?body.hop:null
    if(push&&left<=0) {
      const k=actor.release?0:1-smooth(0,.35,-left)
      body.rise+=k*launchLift(leg,gait,0,push.speed)
      pose.position.addScaledVector(pose.forward,k*.5*gait.extend*push.drift)
    }else if(push) {
      body.rise+=launchLift(leg,gait,left,push.speed)
      pose.position.addScaledVector(pose.forward,.5*gait.extend*push.drift*clamp(1-left/gait.extend)**2-
        .08*leg*smooth(gait.brace,gait.extend,left)*smooth(0,gait.extend,left))
    }
    if(touch&&now>=touch.at&&now<touch.at+gait.load) {
      const x=(now-touch.at)/gait.load
      body.rise+=settle(x,0,touch.speed*gait.load)-.18*leg*min(1,touch.speed/.35)*flex(x)
    }
    pose.position.addScaledVector(pose.up,body.rise)
    if(!open)pose.pitch=body.pitch
    // The body reaches 20 degrees at toe-off, then follows the path.
    const gone=launch?now-launch.at:9
    const goal=hypot(o.x-actor.gx,o.z-actor.gz,o.y-actor.gy)
    const settling=actor.patch!=null||actor.gy<=.05
    if(push)pose.pitch=left>0?-.06*smooth(gait.brace,gait.extend,left)*smooth(0,gait.extend,left)+.349*smooth(gait.extend,0,left):
      .349+(pose.pitch-.349)*smooth(0,.3,gone)
    const arrive=open&&settling&&(!push||gone>0)?(1-smooth(.7*leg,5.2*leg,goal))*smooth(.13,.34,gone):0
    if(open&&!(push&&left>0)) {
      pose.pitch+=arrive*(.21*unfold*smooth(0,1.4*leg,goal)-pose.pitch)
      pose.bank*=1-arrive
    }
    const loaded=!push||left>0
    rig(pose)
    for(let j=0;j<2;j++) {
      if(walking) {
        W.makeBasis(frame.forward,frame.up,frame.across).setPosition(pose.position).multiply(feet[j])
      }else if(push&&left>0||!open&&!hop||open&&!push&&!actor.aloft||touch&&now>=touch.at&&open&&!push) {
        const at=gait.hop&&actor.print&&!(touch&&now<touch.at)?actor.print:o
        print(W,at.x,at.z,o.y,at.heading??o.heading,j,push?-.72*smooth(.8*gait.extend,0,left):0,now)
      }else if(hop) {
        hopFoot(step,hop,gait,now,j)
        const y=o.y,h=hop.h+hop.turn,along=(j?1:-1)*gait.lead*1.05*leg
        const from=hop.from
        if(step.swing<=0)print(W,from.x,from.z,y,from.heading,j,step.roll,now,from.lead?along:0)
        else if(step.swing>=1)print(W,hop.tx,hop.tz,y,h,j,step.roll,now,along)
        else {
          print(A,from.x,from.z,y,from.heading,j,-.72,now,from.lead?along:0)
          print(B,hop.tx,hop.tz,y,h,j,.3,now,along)
          travel(W,A,B,smooth(0,1,step.swing),step.lift,pose.up)
        }
      }else {
        // Reach down for the landing, otherwise release the last grip.
        const fade=now-heldAt<.4?1-smooth(0,.15,gone):0
        if(fade>0)mix(feet[j],feet[j],held[j],fade)
        if(arrive>0) {
          print(W,o.x,o.z,o.y,o.heading,j,.3*smooth(0,.9*leg,goal),now)
          mix(feet[j],feet[j],W.premultiply(inverse),arrive)
        }
        continue
      }
      regrip(pose,j,now,walking)
      feet[j].multiplyMatrices(inverse,W)
      if(loaded) {held[j].copy(feet[j]);if(j)heldAt=now}
    }
    if(!open||loaded) {if(walking!==walked)walked=walking;last=now}
  }
  // A change between walking and standing takes a short corrective step.
  // The new print is final. Only the displacement from the old one decays.
  function regrip(pose,j,now,walking) {
    p.setFromMatrixPosition(W)
    if(now-last>.112||now<last)shiftAt=-Infinity
    else if(walked!==null&&walking!==walked) {
      shift[j].subVectors(before[j],p)
      if(j)shiftAt=now
      p.add(shift[j])
    }
    const u=(now-shiftAt)/.15
    if(u>=0&&u<1&&!(walked!==null&&walking!==walked)) {
      const d=shift[j].length()
      if(d>.0004) {
        p.addScaledVector(shift[j],1-smooth(0,1,u))
          .addScaledVector(pose.up,min(.24*leg,.7*d)*sin(Math.PI*u))
      }
    }
    before[j].copy(p)
    W.setPosition(p)
  }
  function closing(o,actor,now) {
    const {climb:route,launch}=actor
    if(!route?.trunk)return 0
    if(now>=route.attached)return 1
    const near=1-smooth(.02*reach,5.2*stand+1.4*tailLength,hypot(o.x-actor.gx,o.z-actor.gz,o.y-actor.gy))
    return near*smooth(.09,.31,launch?now-launch.at:9)
  }
  /** Trunk grip. Returns false while the bird is on its approach. */
  function trunk(pose,o,actor,now) {
    let route=actor.climb?.trunk?actor.climb:null,k=1,left=Infinity
    if(route) {
      // Swing the body upright before the bill reaches the bark.
      k=closing(o,actor,now)
      if(k<=0)return false
    }else if(actor.release&&actor.launch) {
      route=actor.release.route
      left=actor.launch.at-now
      k=1-smooth(0,.21,-left)
      if(k<=0)return false
    }else return false
    let hitch=route.hitch
    if(!hitch||route.last&&now<route.last.at+route.last.duration)hitch=route.last
    let from=actor.release&&!actor.climb?actor.release.travel:actor.climbTravel,to=from,u=0
    if(hitch) {
      from=hitch.from;to=from+hitch.distance
      u=clamp((now-hitch.at)/hitch.duration)
    }
    sampleHitch(climb,u)
    const length=to-from,at=from+length*climb.rise
    const out=left<gait.extend?1-max(0,left)/gait.extend:0
    const ease=left<gait.brace?smooth(gait.brace,gait.extend,left)*(1-out):0
    const pitch=tilt-climb.pitch*(gait.tail?1:.4)+.34*out*out
    bark(route,at,0,now,F)
    // Body, then feet and tail against the bark in the same frame.
    q.copy(F.position).addScaledVector(F.up,stand-length*climb.lean-.2*leg*ease+.5*leg*out*out)
    a.setFromRotationMatrix(A.makeBasis(F.forward,F.up,F.across).multiply(turn.makeRotationZ(pitch)))
    orient(frame,pose.up,pose.forward,pose.bank,pose.pitch)
    b.setFromRotationMatrix(B.makeBasis(frame.forward,frame.up,frame.across))
    b.slerp(a,k)
    pose.position.lerp(q,k)
    A.makeRotationFromQuaternion(b)
    A.extractBasis(pose.forward,pose.up,pose.across)
    pose.bank=pose.pitch=0
    rig(pose)
    const M=pose.transforms,grip=left>0?smooth(.63,1,k):0
    for(let j=0;j<2;j++) {
      const w=(j?1:-1)*az*.52,stagger=gait.tail?0:(j?1:-1)*.42*leg
      const phase=clamp(climb.air+(j?.04:-.04)*sin(Math.PI*climb.air))
      const grab=(s,m,roll)=>rolled(m,bark(route,s+reach+stagger,w,now,F),roll)
      if(left>0) {
        const curl=-.55*max(smooth(.4,.52,u)*(1-smooth(0,1,phase)),out)
        if(phase<=0||phase>=1)grab(phase>=1?to:from,W,phase>=1?0:curl)
        else {
          grab(from,A,curl);grab(to,B,0)
          travel(W,A,B,smooth(0,1,phase),.3*leg*sin(Math.PI*phase),F.up)
        }
        W.premultiply(inverse)
        mix(M.feet[j],M.feet[j],W,grip)
        held[j].copy(M.feet[j]);heldAt=now
      }else mix(M.feet[j],M.feet[j],held[j],1-smooth(0,.15,-left))
    }
    walked=null
    if(M.head)M.head.multiply(turn.makeRotationZ(-.2*k))
    if(M.tail) {
      const base=Math.atan2(M.tail.elements[1],M.tail.elements[0])
      let angle=-tilt*.5
      if(gait.tail) {
        // Point the stiff tail at a fixed spot on the bark.
        bark(route,(u<.5?from:to)+brace,0,now,F)
        p.copy(F.position).addScaledVector(F.up,tail.geo.boundingBox?-.5*tail.geo.boundingBox.min.y:0).applyMatrix4(inverse).sub(socket)
        angle=(left<gait.extend?.1:0)+Math.atan2(-p.y,-p.x)*climb.tail*(1-out)+(1-climb.tail)*(.02+.08*sin(Math.PI*u))
      }
      M.tail.makeRotationZ(base+(angle-base)*k).setPosition(socket)
    }
    return true
  }
  return {locate,ground,trunk,flying,closing}
}
