import { Color } from 'three'
import { mix, limit, smooth, noise } from '../skin.js'

// Contact wear and adhered loam of the excavation collection.
const oxide=new Color(0x794626),wet=new Color(0x402c1f),dust=new Color(0xa98258)
const oil=new Color(0x472d18),iron=new Color(0xb3b4ad),silt=new Color(0x866446)
const rise=smooth,abs=Math.abs
const spot=(x,y)=>Math.exp(-x*x-y*y)
const ramp=(x,c,r)=>smooth(r,0,abs(x-c))

// Evaluate contact and run-off in object space. The film only covers actual
// triangles, so it cannot bridge the handholds, wire eye or open bucket.
function marks(kind,id,slot,seed,x,y,z,u,v,out){
  const phase=seed*.00013+1.732
  const p=2.7*x-4.1*y+3.3*z
  const stain=.5+noise(phase+x+z*.37,y+z+phase*.6,26,34,32)
  const scuff=.5+noise(x+y*.37+phase,z-y*.87,111,85,54)
  const patches=stain*.66+scuff*.34
  let coverage=0,wash=0,wear=0,polish=0,fade=1,tone=silt
  let U=u*2.7,V=v*2.7
  if(kind==='trowel'){
    if(id.startsWith('trowel.blade')){
      const t=limit((x-.001)/.134),edge=abs(z)/(.032*(1-t)**.91+.00013)
      const heel=rise(.084,.001,x),socket=spot((x-.007)/.026,z/.010)
      const left=spot((x-.053)/.043,(z+.009)/.008)
      const scrape=ramp(z-.003+.12*(x-.05),0,.0048)*rise(.018,.051,x)
      const land=rise(.81,.985,edge),nose=rise(.67,.97,t)
      const back=id.endsWith('underside')
      coverage=(.19+.44*heel+.47*socket+.29*left+.47*patches-.39*scrape)*(1-.91*land)*(1-.67*nose)
      if(back)coverage*=.77
      if(id.includes('.edge.')||id.endsWith('.point'))coverage=0
      wash=.21+.63*coverage
      wear=.22*heel+.18*socket
      polish=(.65*land+.22*scrape+.28*nose)*(.6+.4*scuff)
      U=x/.080+.19*z;V=z/.064+.32*t
      tone=wet
    }else if(slot==='wood'){
      const hand=ramp(x,-.088,.043),joint=ramp(x,-.043,.022)
      const rest=rise(.019,.003,y)
      fade=.81-.46*hand-.23*rest
      coverage=(.05+.43*joint+.58*rest+.39*hand*patches+.41*scuff*stain)
      wash=.12+.59*hand*patches+.27*joint
      tone=oil
    }else if(id==='trowel.cranked-tang'){
      const recess=rise(.044,.002,y)
      coverage=.16+.67*recess+.32*patches
      wash=.08+.49*recess;wear=.37*recess+.18*scuff
    }else if(id.includes('ferrule')||id.includes('.pin.')){
      coverage=.21+.44*patches
      wash=.18+.24*stain;wear=.22*scuff;polish=.19*rise(.51,.91,scuff)
    }
  }else if(kind==='dustBrush'){
    if(slot==='bristle'){
      const grain=.5+.5*Math.sin(1261*z+phase+.62*Math.sin(z*493))
      const tips=rise(.072+.012*grain,.106-.009*scuff,x)
      const roots=rise(.077,.067,x)
      const stripe=.5+.5*Math.sin(z*230+phase)
      const split=id.includes('worn-split')||id.includes('contact.')
      const body=id.includes('fan-bristle-ridge')
      wash=limit(.14+(.71+.31*stripe)*tips+.25*roots+.20*grain+.065*stripe)
      fade=.91-.43*tips-.13*roots
      tone=split||tips>.45?wet:silt
      coverage=body?rise(.079,.110,x)*(.49+.42*stripe+.34*patches):0
      U=x/.046;V=z/.041+.11*y
    }else if(slot==='wood'){
      const hand=ramp(x,-.03,.057),end=rise(-.088,-.111,x)
      const neck=rise(-.006,.032,x)
      wash=.13+hand*(.31+.46*scuff)+.29*neck
      fade=.85-.32*hand-.31*end
      tone=oil
      coverage=.12+.45*end+.36*neck+.47*hand*patches+.34*scuff*stain
    }else{
      const seam=rise(.046,.068,x)
      coverage=.20+.38*seam+.39*patches
      wash=.31+.40*seam;wear=.21+.24*patches
    }
  }else if(kind==='findsTray'){
    if(slot==='steel'){
      wear=.44+.24*stain;wash=.19;return tint(out,0,wash,wear,0,.8,oxide,U,V)
    }
    const ground=rise(.052+.016*(stain-.5),.004,y)
    const end=id.startsWith('end.'),bed=id.startsWith('bed.')
    const wall=end?z:x
    const corner=rise(end?.096:.137,end?.132:.186,abs(wall))
    const inner=id.endsWith('.face.-1')||id.includes('.handhold')
    const ring=Math.hypot(Math.max(0,abs(z)-.0445),y-.079)
    const grip=end?rise(.037,.013,ring):0
    const low=rise(.066,.015,y)
    const drip=rise(.12,.45,noise(wall+.28*(end?1:0)+phase,y+.28,106,13)) * rise(.093,.042,y)
    const nail=end?spot((abs(z)-.129)/.0095,(y-.056)/.011):0
    const pushed=bed?rise(.11,.18,abs(x))+rise(.075,.118,abs(z)):0
    if(bed){
      const crack=ramp(abs(z),.041,.009)
      coverage=.42+.31*limit(pushed)+.27*crack+.51*patches
      wash=.36+.3*limit(pushed)+.14*crack
      U=(x+.23*z)/.177;V=(z-.35*x)/.157
    }else{
      coverage=.06+.54*ground+.16*low+.17*corner+.22*drip+.27*patches+.27*stain*scuff
        +.28*grip+.23*Number(inner)*low+.17*nail
      wash=.12+.26*ground+.17*low+.42*grip+.19*corner+.26*drip+.33*nail
      if(id.includes('.edge')||id.includes('.handhold')){U=u*2.5;V=v*2.5}
      else {U=(wall+.31*y)/.172+(end?.46:0);V=(y-.36*wall+.006*Math.cos(45*wall))/.177}
    }
    tone=grip>.5?oil:wet
    fade=.89-.24*ground-.15*corner-.12*stain
    if(id.includes('nick.')||id.includes('bruise'))coverage=0
  }else if(kind==='digBucket'){
    if(slot==='resin'&&!id.startsWith('wear.')){
      const base=rise(.128,.012,y)
      const streak=rise(.045,.34,noise(u*2+.06*p,v,46,3))
      const inside=id.includes('lining')||id==='base.inner'
      const lip=rise(.270,.287,y)
      coverage=.07+.61*base+.31*stain+.29*streak+.17*lip+(inside?.19:0)
      wash=.06+.30*base+.14*lip*scuff
      tone=dust
      U=u*2;V=v*2
    }else if(slot==='steel'){
      const hook=rise(.115,.155,abs(x))
      wear=.06+.34*hook;wash=.07+.20*stain
      if(!id.startsWith('bail.'))coverage=.24+.39*patches
    }
  }else if(kind==='surveyStake'){
    const base=rise(.115,.004,y)
    const collar=spot((y-.345)/.019,(z-.018)/.011)
    coverage=.06+.86*base+.29*patches+.39*collar
    wash=.07+.51*base+.13*patches+.22*collar;fade=.94
    if(slot==='paint'){coverage=.11+.28*patches;fade=.90;wash=.08}
  }else if(kind==='levelStaff'||kind==='photoScale'){
    const upright=kind==='levelStaff',foot=upright?rise(.112,.007,y):rise(.117,.15,abs(x))
    const marks=id.includes('Scale.block')||id.startsWith('staff.E')||id.includes('Digit')||id.includes('label')||id.includes('tick')
    if(slot==='wood'||slot==='steel'){
      wash=.12+.43*foot;coverage=.12+.47*foot+.27*patches
    }else{
      wash=marks?.06:.055+.15*foot
      coverage=marks?0:.18+.43*foot*patches
    }
  }
  return tint(out,coverage,wash,wear,polish,fade,tone,U+phase%1,V+phase*.73%1)
}
function tint(q,coverage,wash,wear,polish,fade,tone,U,V){
  q.cover=limit(coverage);q.U=U;q.V=V
  const w=limit(wash),p=limit(polish),r=limit(wear)
  q.mul=fade*(1-w)*(1-p)*(1-r)
  const bias=k=>mix(mix(tone[k]*w,oxide[k],r),iron[k],p)
  q.red=bias('r');q.green=bias('g');q.blue=bias('b')
  return q
}

/** Ages the vertex colours of one skin where hands, soil and ground reach it. */
export function marked({id,name:slot},g) {
  if (slot==='soil'||slot==='sherd') return
  const {position:p,uv,color}=g.attributes,c=color.array,q={},strength=1-(1-this.level)**1.65
  for (let i=0;i<p.count;i++) {
    marks(this.plan.kind,id,slot,this.seed,p.getX(i),p.getY(i),p.getZ(i),uv.getX(i),uv.getY(i),q)
    // Adhered loam, as a tint. Its loose crumbs are modelled by the emitter.
    const film=.52*smooth(.3,.95,q.cover)*(slot==='bristle'?.5:1)
    const own=[q.red,q.green,q.blue],earth=[dust.r,dust.g,dust.b]
    for (let k=0;k<3;k++) {
      const aged=mix(c[3*i+k]*q.mul+own[k],earth[k]*.72,film)
      c[3*i+k]=mix(c[3*i+k],aged,strength)
    }
  }
}
