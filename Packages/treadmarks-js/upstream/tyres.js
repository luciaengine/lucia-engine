import {Vector3} from 'three';
import {transferCoating} from './soles.js';

const {max,min}=Math;
const sat=x=>max(0,min(1,x));

// Support of the rounded tread against a plane (axle is unit length).
// Reduces to the bottom of the wheel on a flat road, moves across the
// rubber when the bike leans or a farm vehicle follows a tilted verge.
export function wheelContactPoint(wheel,normal,out){
  const n=normal,axis=wheel.axle,r=wheel.radius;
  const round=min(r,wheel.width*.5),len=n.length();
  if(!(len>0))throw new RangeError('A tyre needs a surface normal');
  out.copy(axis).multiplyScalar(axis.dot(n)).sub(n);
  if(out.lengthSq()<1e-12)return out.copy(wheel.center).addScaledVector(n,-r/len);
  return out.setLength(r-round).add(wheel.center).addScaledVector(n,-round/len);
}

// A load stays on the rubber sector that picked it up. The dark stain
// recurs once per turn, with a much fainter continuation on adjacent lugs.
// A puddle under one wheel cannot wet its neighbours or the whole axle.
const maxSectors=128;
function rollingState(){
  return {id:null,last:-2,p:new Vector3(),length:0,phase:0,travel:0,sliding:0,prior:-1,
    kind:'',radius:0,width:0,sectors:0,pitch:0,
    rubber:new Float32Array(4*maxSectors),times:new Float64Array(maxSectors)};
}
function bind(record,w){
  const circumference=2*Math.PI*w.radius;
  const sectors=min(maxSectors,max(4,Math.round(circumference/.37)));
  record.id=w.id;record.kind=w.kind;record.radius=w.radius;record.width=w.width;
  record.sectors=sectors;record.pitch=circumference/sectors;record.last=-2;
}
function coat(roll,hit){
  const {rubber:a,times,prior,sectors}=roll,{sector}=hit,k=4*sector;
  const t=max(0,hit.time-times[sector]);
  const powder=hit.material==='snow',pool=sat(hit.depth/.006);
  const load=hit.kind==='bike'?.57:hit.kind==='van'?.72:1;
  let water=a[k]*Math.exp(-t/8),dirt=a[k+1]*Math.exp(-t/31);
  let snow=a[k+2]*Math.exp(-t/12),leaves=a[k+3]*Math.exp(-t/6);
  const gap=Math.abs(prior-sector);
  if(prior>=0&&(gap===1||gap===sectors-1)){
    // Smear only a fraction of the neighbouring load. Age it from that
    // lug's strike, never from the previous visit to the receiving lug.
    const i=prior*4,age=max(0,hit.time-times[prior]);
    water+=a[i]*.32*Math.exp(-age/8);a[i]*=.68;
    dirt+=a[i+1]*.24*Math.exp(-age/31);a[i+1]*=.76;
    snow+=a[i+2]*.16*Math.exp(-age/12);a[i+2]*=.84;
    leaves+=a[i+3]*.27*Math.exp(-age/6);a[i+3]*=.73;
  }
  transferCoating(hit,min(water,1),min(dirt,1),min(snow,1),min(leaves,1),true);
  a[k]=hit.water;a[k+1]=hit.mud;a[k+2]=hit.snow;a[k+3]=hit.leaves;
  times[sector]=hit.time;
  roll.prior=sector;
  hit.pressure=hit.submerged?0:powder?load:hit.hard?hit.cover*.25*load:
    load*(hit.material==='sand'||hit.material==='wetSand'?.89:hit.material==='earth'?.53:hit.material==='mud'?.94*(1-.5*pool):hit.material==='leaves'?.49:0);
}

// A reader visits active wheels once per fixed update. Only travel into a
// new tread block queries the ground. All vectors in the event are borrowed.
export function tyreStream({sample,onRoll,capacity=64}){
  if(!Number.isSafeInteger(capacity)||capacity<1)throw RangeError('Expected positive wheel capacity');
  const records=Array.from({length:capacity},rollingState),motion=new Vector3(),low=new Vector3();
  const hit={tyre:true,position:new Vector3(),up:new Vector3(),forward:new Vector3(),right:new Vector3(),
    hard:false,material:'earth',submerged:false,wet:0,depth:0,cover:0};
  const stats={sampled:0,rejected:0,emitted:0,maxGap:0};
  let step=0,dt,time,state,grounded;
  function roll(w){
    if(!grounded&&w.occupied)return;
    let record=null,oldest=records[0];
    for(let i=0;i<capacity;i++){
      const r=records[i];
      if(r.id===w.id){record=r;break}
      if(r.last<oldest.last)oldest=r;
    }
    if(w.parked){
      if(record?.last===step-1&&record.p.distanceToSquared(w.position)<1e-8)record.last=step;
      return;
    }
    if(!(w.radius>.01&&w.width>0&&Number.isFinite(w.radius+w.width)))throw RangeError('Invalid tyre dimensions');
    if(w.angularSpeed!==undefined&&!Number.isFinite(w.angularSpeed))throw RangeError('Invalid wheel speed');
    if(!record||record.kind!==w.kind||record.radius!==w.radius||record.width!==w.width){
      if(!record&&oldest.last===step){stats.rejected++;return}
      record??=oldest;
      bind(record,w);
    }
    const p=record.p;
    const skip=record.last!==step-1||w.position.distanceToSquared(p)>16;
    record.last=step;
    if(skip){
      p.copy(w.position);
      record.length=record.phase=record.travel=record.sliding=0;record.prior=-1;
      record.rubber.fill(0);
      record.times.fill(0);
      return;
    }
    const distance=motion.subVectors(w.position,p).projectOnPlane(w.up).length();
    const {pitch,sectors}=record;
    const groundTravel=motion.dot(w.forward)<0?-distance:distance;
    // Signed radians per second about the axle, positive for forward
    // rolling. Without an encoder, retain the original no-slip behaviour.
    const roll=w.angularSpeed===undefined?groundTravel:w.angularSpeed*w.radius*dt;
    const travel=max(distance,Math.abs(roll));
    if(travel<.00001)return;
    if(!Number.isFinite(travel)||travel>pitch*128){record.last=-2;stats.rejected++;return}
    const direction=distance>.00001?(groundTravel<0?-1:1):(roll<0?-1:1);
    const slip=Math.abs(roll-groundTravel);
    let consumed=0;
    for(let d=pitch-record.length;d<=travel;d+=pitch){
      const frac=d/travel;
      hit.slip=record.sliding+slip*(frac-consumed);
      record.sliding=0;consumed=frac;
      hit.travel=record.travel+roll*frac;
      hit.spinSpeed=Math.abs(roll)/dt;
      hit.id=w.id;hit.kind=w.kind;hit.front=w.front;hit.width=w.width;
      hit.radius=w.radius;hit.pitch=pitch;hit.age=(1-frac)*dt;
      hit.speed=distance/dt;hit.time=time-hit.age;
      hit.position.lerpVectors(p,w.position,frac);
      hit.up.copy(w.up);
      const floor=low.copy(hit.position);
      // Distance between samples is unsigned. Wheel rotation is signed,
      // including reversals before one complete pitch has passed.
      const phase=Math.round(record.phase+roll*frac/pitch);
      hit.sector=(phase%sectors+sectors)%sectors;
      hit.reverse=direction<0;
      hit.material='earth';hit.submerged=hit.hard=false;hit.wet=hit.depth=hit.cover=hit.sinkDepth=hit.excavated=0;
      hit.forward.copy(w.forward);hit.right.crossVectors(hit.forward,hit.up).normalize();
      stats.sampled++;
      if(!sample(hit,state,w)){record.prior=-1;continue;}
      if(w.axle&&w.center){
        // Translate the wheel centre back to the event's substep. Keep
        // the cached host wheel immutable during the entire operation.
        const x=floor.x-w.position.x,y=floor.y-w.position.y,z=floor.z-w.position.z;
        wheelContactPoint(w,hit.up,floor);
        floor.x+=x;floor.y+=y;floor.z+=z;
      }
      const gap=floor.sub(hit.position).dot(hit.up);
      const truck=w.kind==='unimog'||w.kind==='truck';
      const tolerance=w.kind==='bike'?.012:truck?.024:min(.085,w.radius*.185);
      if(!Number.isFinite(gap)||gap>tolerance||gap< -min(.205,w.radius*.4)){
        stats.rejected++;record.prior=-1;
        continue;
      }
      hit.gap=gap;
      stats.maxGap=max(stats.maxGap,Math.abs(gap));
      // Project lateral lean onto the plane, never stamp a floating hub.
      hit.position.add(floor).addScaledVector(hit.up,-gap);
      if(distance>.00001)hit.forward.copy(motion);
      else hit.forward.copy(w.forward).multiplyScalar(direction);
      hit.forward.projectOnPlane(hit.up).normalize();
      hit.right.crossVectors(hit.forward,hit.up).normalize();
      coat(record,hit);
      if(!hit.submerged){stats.emitted++;onRoll(hit)}
    }
    record.length=(record.length+travel)%pitch;
    record.phase=(record.phase+roll/pitch)%sectors;
    record.travel+=roll;record.sliding+=slip*(1-consumed);
    p.copy(w.position);
  }
  function update(reader,next,delta,clock,down=true){
    if(!(delta>0)||next.paused)return;
    if(clock<time)forget();
    state=next;dt=delta;time=clock;grounded=down;
    step++;
    reader.visit(roll);
  }
  function forget(){
    for(let i=0;i<capacity;i++){records[i].id=null;records[i].last=-2}
  }
  return {update,stats,reset(){
    step=stats.sampled=stats.emitted=stats.rejected=stats.maxGap=0;
    forget();
  }};
}
