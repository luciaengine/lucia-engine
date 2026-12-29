// Two-footed travel, leg launches and trunk hitches of small birds.
// The world stores a few event times. Everything between them is evaluated
// analytically, so a draw at any rate sees the same take-off and landing.
import { animalSpecies } from './animals.js'
import { clamp, smooth } from './frame.js'

const hoppers=new Set(['robin','blackbird','blue-tit','great-tit','house-sparrow','tree-sparrow','wren',
  'goldfinch','yellowhammer','linnet','bullfinch','song-thrush','jay','black-redstart','nuthatch',
  'great-spotted-woodpecker','green-woodpecker','cuckoo'])
const climbers=new Set(['nuthatch','great-spotted-woodpecker','green-woodpecker'])
const G=9.81,cache=new Map()

// Magpies walk at foraging speed. Their out-of-phase hop starts above it.
// Swing time stays constant in the published trials, so speed changes the
// length of a hop and the pause between hops.
export function birdGait(key,profile) {
  if(profile.attack!=='peck'||profile.aloft||profile.wades||profile.water||!profile.air||profile.clearance)return null
  if(cache.has(key))return cache.get(key)
  const {length,profile:shape,kind,habitat}=animalSpecies[key]
  let gait=null
  if(kind==='bird'&&habitat!=='swim'&&!['pigeon','dove','gamebird','poultry','pheasant'].includes(shape)) {
    const magpie=key==='magpie',leg=length*(magpie?.162:.19),scale=(leg/.0265)**.35
    gait=Object.freeze({hop:hoppers.has(key),run:magpie,climb:climbers.has(key),leg,
      swing:.067*scale,load:.09*scale,min:1.9*leg,max:5.5*leg,lead:magpie?.16:.03,
      // Zebra finch: leg extension takes 28.3 ms and ends at 1.74 m/s.
      extend:.0283*scale,brace:Math.ceil((.0283+.055)*scale*30)/30,
      hitch:.32*length,hitchTime:.1375*Math.sqrt(.32*length/.066),tail:key!=='nuthatch'})
  }
  cache.set(key,gait)
  return gait
}

/** Longest sustainable ground speed without leaving the reach of the leg. */
export const hopSpeed=gait=>gait.max/(gait.swing+gait.load)

// Position along one hop. The body leans ahead of the planted toes before
// take-off and is still travelling when they touch down again.
function lead(hop,gait) {
  const k=gait.load/(3*(hop.land-hop.at)),d=Math.hypot(hop.tx-hop.x,hop.tz-hop.z)
  return d*k/(1+2*k)
}
export function settle(x,lift,speed) {
  const y=(1-x)**3
  return y*(lift+(3*lift-speed)*x)
}
export const flex=x=>16*x*x*(1-x)*(1-x)

/** Trunk station, height and attitude. `last` is the preceding landing. */
export function sampleHop(out,hop,last,gait,now) {
  const {leg,load}=gait
  out.rise=out.pitch=0
  out.x=out.z=0
  const stretch=.06*leg
  function side(h,x,s) {
    const T=h.land-h.at,d=Math.hypot(h.tx-h.x,h.tz-h.z)||1,k=s*lead(h,gait)*(1-x)**3/d
    out.x+=k*(h.tx-h.x);out.z+=k*(h.tz-h.z)
    out.rise+=settle(x,stretch,G*T*.5*load)-.13*leg*flex(x)
    out.pitch+=s*.1*(1-x)**2*(1+2*x)
  }
  if(hop&&now>=hop.at&&now<hop.land) {
    const T=hop.land-hop.at,s=(now-hop.at)/T,d=Math.hypot(hop.tx-hop.x,hop.tz-hop.z)||1
    const u=(lead(hop,gait)*(1-2*s)+d*s)/d,turn=smooth(0,1,s)
    out.x=hop.x+u*(hop.tx-hop.x);out.z=hop.z+u*(hop.tz-hop.z)
    out.heading=hop.h+turn*hop.turn
    out.rise=stretch+G*.5*T*T*s*(1-s)
    out.pitch=.1*(1-2*s)
    return out
  }
  const before=hop&&now>=hop.land?hop:last
  const next=hop&&now<hop.at?hop:null
  if(before&&now<before.land+load)side(before,clamp((now-before.land)/load),-1)
  if(next&&now>next.at-load)side(next,clamp((next.at-now)/load),1)
  const at=next??before
  out.x+=next?next.x:before?.tx??0
  out.z+=next?next.z:before?.tz??0
  out.heading=next?next.h:before?before.h+before.turn:0
  return out
}

/** Foot cycle: `u` below zero loads the old print, above one the new one. */
export function hopFoot(out,hop,gait,now,side) {
  const T=hop.land-hop.at,shift=(side?1:-1)*gait.lead*T
  const u=(now-hop.at-shift)/T
  out.swing=clamp(u)
  // The hallux leaves before the third digit and is the first to land.
  const push=smooth(-.55*gait.load/T,0,u)
  const land=1-smooth(1,1+.2*gait.load/T,u)
  out.roll=u<0?-.72*push:u<1?-.72+1.02*smooth(0,1,u):.3*land
  out.lift=.27*gait.leg*Math.sin(Math.PI*out.swing)
  return out
}

// Mean trunk hitch: rise, approach to the bark and pitch, relative to
// the hitch length. The small net drift is removed to close the cycle.
const climbRise=[0,.015,.059,.168,.376,.624,.812,.931,.975,.995,1]
const climbLean=[0,.0144,.0218,.0312,.0376,.032,.0304,.0218,.0142,.0056,0]
const climbPitch=[0,1.18,4.26,10.14,14.12,14.9,12.88,8.46,4.34,1.32,0]
function curve(row,u) {
  const x=clamp(u)*10,i=Math.min(9,Math.floor(x)),t=x-i
  const a=row[Math.max(0,i-1)],b=row[i],c=row[i+1],d=row[Math.min(10,i+2)]
  return b+.5*t*(c-a+t*(2*a-5*b+4*c-d+t*(3*(b-c)+d-a)))
}
export const hitchRise=u=>curve(climbRise,u)
export function sampleHitch(out,u) {
  out.rise=curve(climbRise,u)
  out.lean=curve(climbLean,u)
  out.pitch=curve(climbPitch,u)*Math.PI/180
  // Mean trials: feet free from .52 to .81. The tail lets go earlier.
  out.air=clamp((u-.52)/.29)
  out.tail=u<.5?1-smooth(.2,.36,u):smooth(.68,.81,u)
  return out
}

/** Height of the hips above a standing pose while the legs launch the body. */
export function launchLift(leg,gait,left,speed) {
  const dip=-.36*leg,start=dip*smooth(gait.brace,gait.extend,left)
  if(left>gait.extend)return start
  const t=1-left/gait.extend
  return dip+.5*speed*gait.extend*t*t
}
