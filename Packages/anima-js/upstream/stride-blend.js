import { Matrix4, Quaternion, Vector3 } from 'three'
import { clamp, offset, smooth } from './frame.js'
import { solver } from './joints.js'

const {min,max,sqrt}=Math
const joint=p=>new Vector3().fromArray(p)

// Capture the outgoing palette only when an action changes. Interpolating
// palette translations directly makes the ankle orbit the rig origin and
// pulls the toe through the ground. Follow actual joints and the world-space
// point of contact instead.
export function gaitTransition(model,motion,actor) {
  const anatomy=model.anchors,limbs=motion==='hoof'||motion==='stride'
  const H=-model.foot
  const legs=limbs?anatomy.legs.map(chain=>chain.map(joint)):null
  const toes=limbs?legs.map(()=>new Vector3()):null
  const pads=motion==='stride'
  let stance=0,hold=-1,landing=-1
  const prev=[],mix=[],poseSolver=limbs?solver(mix):null
  const cut=new Vector3(),q=new Quaternion(),r=new Quaternion()
  const t=new Vector3(),u=new Vector3(),s=new Vector3(),v=new Vector3()
  const A=new Vector3(),B=new Vector3(),C=new Vector3(),D=new Vector3()
  const axis=new Vector3(),pole=new Vector3(),pref=new Vector3(),pastern=new Vector3()
  let gait,wet,last,lastTime=-Infinity,start=-Infinity,span=0,fromHeight=0,height=0
  function begin(input) {
    const {seconds:now,gait:next,afloat}=input
    if(now<lastTime||now-lastTime>.124)start=-Infinity
    else if(last&&(gait!==next||wet!==afloat)) {
      for(let j=0;j<last.skin.length;j++) (prev[j]??=new Matrix4()).copy(last.skin[j])
      stance=0
      if(limbs)for(let i=0;i<4;i++){
        toes[i].copy(last.paws[i].toe)
        if(last.paws[i].planted)stance|=1<<i
      }
      start=now;fromHeight=height
      const eating=next==='graze'||next==='root'||next==='forage'
      const timed=pads&&input.actionRemaining!=null&&(next==='sit'||next==='sleep')
      span=timed?.137:eating?.427:next==='sleep'||next==='rest'?.693:next==='sit'?.376:
        next==='alert'?.197:next==='jump'&&model.key==='red-fox'&&input.actionStyle==='pounce'?.122:
        next==='jump'?.062:next==='gallop'||next==='run'?.095:.127
    }
    lastTime=now;gait=next;wet=afloat
  }
  function interpolate(m,j,k) {
    prev[j].decompose(t,q,s);m.decompose(u,r,v)
    m.compose(t.lerp(u,k),q.slerp(r,k),s.lerp(v,k))
  }
  function through(out,bind,j,k) {
    out.copy(bind).applyMatrix4(prev[j])
    return out.lerp(pref.copy(bind).applyMatrix4(mix[j]),k)
  }
  function leg(pose,i,k,age) {
    const paw=pose.paws[i],tip=paw.bindToe
    const [a,b,c,d]=legs[i],j=18+i*4
    const ankle=mix[j+3]
    through(A,a,j,k);through(B,b,j+1,k);through(C,c,j+2,k)
    // During a handover the next clip can already have a different
    // support pattern. Give the relocating foot a short, low recovery arc.
    const delta=toes[i].distanceTo(paw.toe)/(H*actor.rigScale)
    const duration=min(span,.133)
    const late=hold===i,first=landing===i
    const transfer=smooth(late?.48*duration:0,first?.34*duration:hold<0||late?duration:.48*duration,age)
    const lift=first?0:smooth(.038,.41,delta)*(pads?.041:.076)*H*4*transfer*(1-transfer)
    cut.lerpVectors(toes[i],paw.toe,transfer).addScaledVector(pose.up,lift*actor.rigScale)
    if(pads&&transfer<1){
      // The incoming beat can put a different foot on the ground. Keep
      // the outgoing support until release, including a blend interrupted
      // by another gait change while a recovering paw is still in the air.
      paw.planted=!!(stance&(1<<i))&&(transfer===0||paw.planted&&delta<.038)
      if(paw.toeDown!=null)paw.toeDown=paw.planted
    }else if(lift>.0001*H){
      paw.planted=false
      if(paw.toeDown!=null)paw.toeDown=false
    }
    paw.toe.copy(cut)
    cut.sub(pose.position)
    if(anatomy.coronet) {
      through(pastern,d,j+2,k)
      pastern.sub(through(t,d,j+3,k))
    }
    // through() uses pref as scratch space. Convert the contact only
    // after recovering the independent fetlock, or it will replace the toe.
    pref.set(cut.dot(pose.forward)/actor.rigLength,cut.dot(pose.up)/actor.rigScale,cut.dot(pose.across)/actor.rigScale)
    interpolate(ankle,j+3,transfer)
    ankle.setPosition(u.setScalar(0))
    cut.copy(tip).applyMatrix4(ankle)
    ankle.setPosition(cut.negate().add(pref))
    D.copy(d).applyMatrix4(ankle)
    if(anatomy.coronet)D.add(pastern)
    const sole=paw.bindSole
    t.copy(sole).applyMatrix4(ankle)
    offset(paw.position,pose,t.x*actor.rigLength,t.y*actor.rigScale,t.z*actor.rigScale)
    // Preserve the ankle-to-hock distance and the bend side of the
    // previous knee. Rebuild all three shaft transforms without seams.
    const shin=d.distanceTo(c),ab=a.distanceTo(b),bc=b.distanceTo(c)
    C.sub(D).setLength(shin).add(D)
    if(A.distanceTo(C)>ab+bc)poseSolver.extend(A,C,D,ab+bc,shin)
    const length=max(.00001,axis.subVectors(C,A).length())
    axis.divideScalar(length)
    pole.subVectors(B,A).projectOnPlane(axis)
    if(pole.lengthSq()<1e-10)pole.set(i<2?-1:1,0,i%2?.1:-.1).projectOnPlane(axis)
    const along=clamp((ab*ab-bc*bc+length*length)/(2*length),-ab,ab)
    B.copy(A).addScaledVector(axis,along).add(pole.setLength(sqrt(max(0,ab*ab-along*along))))
    poseSolver.segment(j,a,b,A,B)
    poseSolver.segment(j+1,b,c,B,C)
    poseSolver.segment(j+2,c,d,C,D)
  }
  function end(pose,base) {
    last=pose
    height=axis.subVectors(pose.position,base.position).dot(base.up)
    const age=lastTime-start
    if(age>=span)return
    const k=smooth(0,span,age),change=(fromHeight-height)*(1-k)
    height+=change
    pose.position.addScaledVector(base.up,change)
    for(let i=0;i<pose.skin.length;i++) {
      if(limbs&&i>=18&&i<34)mix[i]=pose.skin[i]
      else interpolate(pose.skin[i],i,k)
    }
    if(pads&&age===0){
      // Carry weight on the closest outgoing contact as the others
      // change station. Keep the existing flight phase of jumps.
      hold=landing=-1
      if(gait!=='jump'){
        let best=Infinity
        for(let i=0;i<4;i++)if(stance&(1<<i)){
          const d=toes[i].distanceToSquared(pose.paws[i].toe)
          if(d<best){best=d;hold=i}
        }
        // A stop can interrupt a suspended stride. Land the nearest
        // available pad directly, without sending it up for another step.
        if(!stance&&gait==='idle'){
          for(let i=0;i<4;i++)if(pose.paws[i].planted){
            const d=toes[i].distanceToSquared(pose.paws[i].toe)
            if(d<best){best=d;landing=i}
          }
        }
      }
    }
    if(limbs)for(let i=0;i<4;i++)leg(pose,i,k,age)
  }
  return {begin,end}
}
