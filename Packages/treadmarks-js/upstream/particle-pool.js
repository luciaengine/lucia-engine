// World-space transients. The caller owns contact sampling, gravity direction,
// light and time. No terrain assets, game state, canvas or per-step allocations.
import * as T from 'three';
import {impactWaves} from './rings.js';

const dust=0,leaf=1,clod=2,drop=3,snow=4,chunk=5,sand=6,slurry=7;
const {smoothstep}=T.MathUtils;
export const materialKinds=Object.freeze({dust,leaf,clod,drop,snow,chunk,sand,slurry});

export function particlePool(parent,{capacity=160,seed=617,gravity=9.81}={},makeCloud){
  if(!(Number.isSafeInteger(capacity)&&capacity>0&&gravity>0&&Number.isFinite(gravity)))
    throw RangeError('Expected positive capacity and gravity');
  const {cloud,positions,marks,velocities,draw}=makeCloud(capacity);
  const {geometry,material}=cloud;
  cloud.name = 'Ground contact · Dust, water, soil, snow and leaves';
  cloud.frustumCulled = false;
  cloud.visible = false;
  parent.add(cloud);
  const motes = Array.from({length: capacity}, () => ({
    origin: new T.Vector3(), up: new T.Vector3(), side: new T.Vector3(), age: Infinity,
    life:0,light:0,fall:0,seed:0,size:0,rise:0,kind:dust,
  }));
  const stats={alive:0,peak:0,steps:0,landings:0,rings:0,emitted:new Uint32Array(8)};
  const point=new T.Vector3(),radial=new T.Vector3(),velocity=new T.Vector3(),waves=impactWaves();
  let cursor=0,dirty=false,serial=seed,disposed=false;
  function next(){
    serial=(Math.imul(serial,1664525)+1013904223)>>>0;
    return serial/4294967296;
  }
  function clear(){
    if(dirty||cloud.visible)for(const m of motes)m.age=Infinity;
    dirty=cloud.visible=false;cursor=stats.alive=0;serial=seed;
    draw(0);
    waves.reset();
  }
  function spawn(kind,origin,up,opacity,age,random){
    const m=motes[cursor++%capacity];
    dirty=true;
    m.seed=random();m.kind=kind;m.light=opacity;m.age=age;m.fall=0;
    m.origin.copy(origin);m.up.copy(up);
    m.rise=kind===leaf?.25:.119;
    stats.emitted[kind]++;
    return m;
  }
  function ring(at,energy,age){
    waves.impact(at,energy,age);stats.rings++;
  }
  function tyre(kind,amount,light,basis,speed,lag,hit,normal,random=next){
    const m=spawn(kind,hit,normal,light*amount,-lag,random);
    const width=basis.width??.028,sink=basis.sinkDepth??0;
    m.origin.addScaledVector(normal,.008+Math.min(.032,basis.depth??0)+sink*.92)
      .addScaledVector(basis.right,(random()-.5)*width);
    if(kind===leaf||kind===dust){
      m.life=kind===leaf?.58+random()*.39:.28+random()*.29;
      m.side.copy(basis.right).multiplyScalar((random()-.5)*(kind===leaf?1.57:.58))
        .addScaledVector(basis.forward,-random()*.34);
      m.size=kind===leaf?.088+.087*random():.089+.057*random();
      if(width>.1){
        m.size*=kind===dust?1.98:1;
        m.rise=kind===dust?.16+.16*random():.22;
        m.side.addScaledVector(basis.forward,-speed*.092);
      }
    }else{
      // The mudguard catches high spray. Gravity returns the rest to the
      // local road plane, including on a climb.
      const spray=kind===drop||kind===slurry;
      const shear=Math.min(1,(basis.slip??0)*4);
      const lift=(spray?.49+random()*1.93:.38+random()*.96)*Math.min(1,.21+.098*speed)+
        (kind===snow?Math.min(1.05,2.8*sink):0)+.57*shear;
      m.life=2*lift/gravity;
      m.side.copy(basis.right).multiplyScalar((random()-.5)*lift*(spray?1.02:1.38))
        .addScaledVector(basis.forward,-(.072+.146*random()+.21*shear)*speed);
      m.size=kind===snow?(random()<.19?.12+.115*random():.014+.039*random()):spray?.009+.021*random():kind===sand?.005+.011*random():.008+.015*random();
    }
  }

  // Multi-axle response. Roll events are spaced by distance, so slowing
  // to a stop reduces both energy and emission frequency automatically.
  function wheel(hit,light=1,dt=0){
    const {material,depth,wet}=hit;
    const speed=Math.max(hit.speed,hit.spinSpeed??0);
    if(speed<.32||hit.submerged)return;
    const splash=material==='snow'?0:smoothstep(depth,.00035,.013);
    const lag=dt-(hit.age??0);
    const drive=smoothstep(speed,.42,5.6);
    const load=Math.min(1,hit.width/.29);
    const power=light*(.42+.58*load)*drive;
    let kind,count;
    if(splash>0){
      ring(hit.position,splash*(.14+.62*drive),-lag);
      kind=material==='mud'?slurry:drop;count=Math.round(splash*(2+6*drive)*(.66+.34*load));
    }else if(material==='snow'){
      kind=snow;count=Math.round(Math.max(hit.cover,(hit.sinkDepth??0)*2.5)*drive*(3+6*load));
    }else if(material==='sand'||material==='wetSand'){
      kind=material==='sand'?sand:clod;count=Math.round((2+4*load)*drive);
    }else if(material==='earth'&&wet<.19){
      kind=dust;count=Math.round((1-wet/.19)*drive*(.95+1.1*load));
    }else if(material==='leaves'){
      kind=leaf;count=next()<(1-wet)*.58*drive?1:0;
    }else if(material==='mud'){
      kind=hit.slip>.02?slurry:clod;count=Math.round((2.2+3.1*load)*wet*drive);
    }else return;
    if(power<=.004)return;
    for(let i=0;i<count;++i)tyre(kind,.5+.49*next(),power,hit,speed,lag,hit.position,hit.up);
  }
  // Pieces broken from a wall start above the new floor. The return
  // time solves y = lift*t - g*t*t/2 at the lower end of the fall.
  function crumble(hit,light,age){
    const {up,position,right,forward}=hit;
    const sink=hit.sinkDepth??0;
    if(sink<.015||hit.submerged)return;
    const grain=hit.material==='sand'||hit.material==='wetSand';
    if(!grain&&hit.material!=='snow')return;
    const count=Math.round(Math.min(1,(hit.excavated??sink)/.08)*(grain?17:6));
    for(let i=0;i<count;i++){
      const sign=i%2?1:-1,lift=next()*(grain?.18:.45);
      const m=spawn(grain?sand:chunk,position,up,light,age+next()*.023,next);
      m.fall=sink*(.59+.38*next());
      m.life=(lift+Math.sqrt(lift*lift+2*gravity*m.fall))/gravity;
      m.origin.addScaledVector(up,m.fall+.007).addScaledVector(right,sign*((hit.width??.145)*.53+.03*next()))
        .addScaledVector(forward,(next()-.5)*.242);
      m.side.copy(right).multiplyScalar(-sign*(.11+.18*next())).addScaledVector(forward,(next()-.5)*.21);
      m.size=grain?.004+.009*next():.02+.049*next()**2;
    }
  }

  // A leg sweeping through the upper layer displaces material even before
  // the next heel strike. Call once per length of scuff, not per frame.
  function scuff(hit,light=1,dt=0){
    if(hit.submerged)return;
    const depth=hit.sinkDepth??0,move=hit.speed??0,age=(hit.age??0)-dt;
    const powder=hit.material==='snow',dry=hit.material==='sand';
    const wet=hit.material==='wetSand'||hit.material==='mud';
    if(!(depth>.008&&move>.01&&(powder||dry||wet)))return;
    const energy=Math.min(1,.18+move*.12+depth*1.6);
    const body=hit.kind==='body';
    const count=Math.round(energy*(powder?24:dry?(body?27:16):5));
    const {position,up,right,forward}=hit;
    for(let i=0;i<count;i++){
      const kind=powder?(next()<.18?chunk:snow):dry?sand:clod;
      const m=spawn(kind,position,up,light*(.59+.4*next()),age,next);
      const side=next()-.5,sign=side<0?-1:1;
      const lift=(.64+next()*2.38)*energy*(powder?1.12:body?.87:.49);
      const rim=body?sign*(hit.width??.58)*.51:side*.19;
      m.origin.addScaledVector(up,.01+depth*(.91+next()*.13)).addScaledVector(right,rim)
        .addScaledVector(forward,body?(next()-.5)*.81:.074+next()*.095);
      m.side.copy(right).multiplyScalar((body?sign*.69:0)+side*3.3*energy)
        .addScaledVector(forward,energy*(body?next()*.85:.53+next()*1.36));
      m.life=2*lift/gravity;
      m.size=powder?(kind===snow&&i%3===0?.116+.14*next():.014+.054*next()**2)
        :dry?(body&&i%4===0?.128+.148*next():.005+.014*next()):.01+.015*next();
    }
  }

  // Sample an expanding sheet around the sole, then break it into
  // separate ballistic droplets. Speed and position come from the impact,
  // so walking, running and landing have different footprints.
  function footfall(hit,light=1,dt=0){
    if(hit.submerged)return;
    const {position,up,right,forward,side,speed,impact,material,landing}=hit;
    const sink=hit.sinkDepth??0;
    const age=(hit.age??0)-dt;
    const wet=hit.wet??0;
    const depth=hit.depth??0;
    const coat=hit.cover??0;
    const water=material==='snow'?0:smoothstep(depth,.00035,.009);
    stats.steps++;if(landing)stats.landings++;
    if(water>0)ring(position,(.36+.64*impact)*Math.sqrt(water),age);
    const strength=landing?1:impact;
    crumble(hit,light,age);
    let kind,count;
    if(material==='mud'&&landing&&wet>.35){
      kind=slurry;count=Math.round(31+29*wet);
    }else if(water>0){
      kind=drop;count=Math.round(water*(landing?43:6+14*strength));
    }else if(material==='snow'&&coat>.19){
      kind=snow;count=Math.round(Math.max(coat,Math.min(1,2.8*sink))*(landing?29:7+12*strength));
    }else if(material==='sand'||material==='wetSand'){
      kind=material==='sand'?sand:clod;count=Math.round((landing?25:5+8*strength)*(material==='sand'?1:.45));
    }else if(material==='leaves'){
      kind=leaf;count=Math.round((landing?8:1+next()*3*strength)*(1-.88*wet));
    }else if(material==='mud'){
      kind=clod;count=Math.round((landing?12:2+4*strength)*wet);
    }else if(material==='earth'&&wet<.17){
      kind=dust;count=Math.round((landing?7:2.6*strength)*(1-wet/.17));
    }else return;
    const start=next()*Math.PI*2;
    for(let i=0;i<count;i++){
      const angle=start+Math.PI*2*(i+next()*.87)/count;
      const x=Math.cos(angle),z=Math.sin(angle);
      const m=spawn(kind,position,up,light*(.67+.27*next()),age,next);
      m.origin.addScaledVector(up,.01+Math.min(.018,depth)+sink*.92)
        .addScaledVector(right,x*.063).addScaledVector(forward,z*.113);
      radial.copy(right).multiplyScalar(x).addScaledVector(forward,z).normalize();
      const push=landing?0:Math.min(.82,speed*.19);
      const force=.18+.82*strength;
      if(kind===leaf||kind===dust){
        m.life=(kind===dust?.36:.52)+next()*.37;
        m.size=kind===dust?.077+.092*next():.076+.066*next();
        m.rise=(kind===dust?.085:.096+.159*next())*force;
        m.side.copy(radial).multiplyScalar((kind===dust?.27:.84)*force)
          .addScaledVector(forward,-.36*push).addScaledVector(right,.1*side);
      }else{
        const speedUp=kind===slurry?3.42:kind===drop?2.45:kind===snow?1.52+sink*3.75:1.04;
        const lift=speedUp*(.32+.68*next())*force;
        m.life=2*lift/gravity;
        const spray=kind===slurry?.92:kind===drop?.63:kind===snow?.71:.48;
        m.side.copy(radial).multiplyScalar(spray*(.35+.75*next())*lift)
          .addScaledVector(forward,push*(.02-.74*next()));
        m.size=kind===slurry?.008+.041*next()**1.7:kind===drop?.009+.025*next()**1.65:kind===snow?(sink>.08&&i%5===0?.123+.068*next():.014+.044*next()):kind===sand?.004+.011*next():.009+.016*next();
      }
    }
  }
  function update(dt){
    if(!Number.isFinite(dt)||dt<0)throw RangeError('Invalid time step');
    waves.update(dt);
    if(!cloud.visible&&!dirty)return;
    dirty=false;
    let count = 0;
    for(let k=0;k<capacity;k++){
      const mote=motes[k];
      mote.age += dt;
      if (mote.age >= mote.life || !Number.isFinite(mote.age)) continue;
      const phase = Math.max(0,mote.age) / mote.life;
      const lift=mote.kind===leaf?mote.rise*Math.sin(Math.PI*phase)+.014*Math.sin(6*Math.PI*phase)*phase:
        mote.kind===dust?mote.rise*phase:
        (.5*gravity)*mote.age*(mote.life-mote.age)-mote.fall*phase;
      point.copy(mote.origin).addScaledVector(mote.side,mote.kind===leaf?mote.age*(1-.46*phase):mote.age).addScaledVector(mote.up,lift);
      positions.setXYZ(count, point.x, point.y, point.z);
      let size=mote.size*(mote.kind===dust?1+phase*1.76:1);
      // A diffuse volume spreads out while heavier chips keep their size.
      if((mote.kind===snow&&size>.082)||(mote.kind===sand&&size>.052))size*=1+phase*.93;
      if(mote.kind===drop||mote.kind===slurry){
        velocity.copy(mote.side).addScaledVector(mote.up,gravity*(.5*mote.life-mote.age));
        velocities.setXYZ(count,velocity.x,velocity.y,velocity.z);
        size=Math.min(mote.kind===slurry?.083:.030,size*(.76+.15*velocity.length()));
      }
      const alpha=Math.min(1,phase*14)*(1-phase*phase)*mote.light;
      marks.setXYZW(count++,size,alpha,mote.kind,mote.seed*6+(mote.kind===leaf||mote.kind===chunk?phase*4:0));
    }
    stats.alive=count;stats.peak=Math.max(stats.peak,count);
    cloud.visible = count > 0;
    draw(count);
  }
  function dispose(){
    if(disposed)return;
    disposed=true;clear();cloud.removeFromParent();geometry.dispose();material.dispose();
  }
  return {cloud,stats,tyre,wheel,footfall,scuff,ring,uniforms:waves.uniforms,clear,update,dispose};
}
