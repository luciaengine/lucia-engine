export const TAU = Math.PI * 2
export const clamp = (x, lo = 0, hi = 1) => Math.min(hi, Math.max(lo, x))
export const mix = (a, b, t) => a + (b - a) * t
export function smooth(a, b, x) {
  const t = clamp((x - a) / (b - a))
  return t * t * (3 - 2 * t)
}
export function sampleRandom(seed) {
  let x = Math.imul(seed ^ (seed >>> 15), seed | 1)
  x ^= x + Math.imul(x ^ (x >>> 7), x | 61)
  return ((x ^ (x >>> 14)) >>> 0) / 4294967296
}
export function random(seed) {
  let s = seed >>> 0
  return () => {
    s = (s + 0x6d2b79f5) | 0
    return sampleRandom(s)
  }
}
export function number(x, name, min = -Infinity, max = Infinity) {
  if (!Number.isFinite(x) || x < min || x > max) throw new RangeError('Invalid ' + name)
  return x
}
export function choice(value, options, name) {
  if (!Object.hasOwn(options, value)) throw new RangeError('Unknown ' + name + ' "' + value + '"')
  return value
}
export function vector(value, n, name) {
  if (value?.length !== n) throw new TypeError(name + ' requires ' + n + ' components')
  for (let i = 0; i < n; i++) number(value[i], name)
  return value
}
// Stable, in place and without the scratch memory of Array.sort. Meant for
// the short draw orders that are sorted again every frame.
export function sortDescending(list,key) {
  for(let i=1;i<list.length;i++){
    const item=list[i]
    let j=i-1
    while(j>=0&&list[j][key]<item[key]){list[j+1]=list[j];j--}
    list[j+1]=item
  }
}
export function periodic(size, seed) {
  const rand = random(seed)
  const field = Float32Array.from({ length: size * size }, rand)
  const i = (x, y) => field[(x & (size - 1)) + (y & (size - 1)) * size]
  return (x, y) => {
    const a = Math.floor(x), b = Math.floor(y)
    const u = smooth(0, 1, x - a), v = smooth(0, 1, y - b)
    return mix(mix(i(a,b), i(a+1,b), u), mix(i(a,b+1), i(a+1,b+1), u), v)
  }
}

// Mean gust over a parcel's actual flight time. Integrating a pair of
// wind components moves the column coherently without dragging old ash
// about at the instantaneous speed of the flame tip.
const sinc=x=>Math.abs(x)<.00001?1:Math.sin(x)/x
export function gust(time,age,phase) {
  const centre=time-.5*age
  return 1+.17*sinc(.917*age)*Math.sin(1.834*centre+phase)+
    .093*sinc(2.07*age)*Math.sin(4.14*centre+.58*phase)
}

// The root can turn as soon as the wind changes. A wisp already in
// flight keeps the displacement it acquired before that change. Store a
// bounded history of wind changes, not all the individual particle states.
// The integrals make a query logarithmic in the number of changes.
// An effect is constructed at t=0 before the host sets its initial
// controls. In that case the first nonzero sample seeds its entire trail.
export function windHistory(primeAtStart=false){
  const n=256,mask=n-1
  const when=new Float64Array(n),vx=new Float64Array(n),vz=new Float64Array(n)
  const X=new Float64Array(n),Z=new Float64Array(n)
  const mean={x:0,z:0}
  let count=0,current=0,time=0,sumX=0,sumZ=0
  function begin(t,x,z){
    if(t<time||!count||t===0||(primeAtStart&&time===0)){
      current=count=1
      when[1]=t;vx[1]=x;vz[1]=z;X[1]=Z[1]=0
    }else if(vx[current]!==x||vz[current]!==z){
      const last=current
      // The first value also defines the infinite pre-roll. Keep it
      // when the first change arrives at that very same instant.
      if(t>when[last]||count===1){
        current=(last+1)&mask
        count=Math.min(n,count+1)
        X[current]=X[last]+(t-when[last])*vx[last]
        Z[current]=Z[last]+(t-when[last])*vz[last]
      }
      when[current]=t;vx[current]=x;vz[current]=z
    }
    time=t
    sumX=X[current]+(t-when[current])*vx[current]
    sumZ=Z[current]+(t-when[current])*vz[current]
  }
  function over(age){
    const t=time-age
    if(count<=1||t>=when[current]||age<1e-6){
      mean.x=vx[current];mean.z=vz[current]
    }else{
      let lo=current-count+1,hi=current
      while(lo+1<hi){
        const m=(lo+hi)>>1
        if(when[m&mask]>t)hi=m
        else lo=m
      }
      const j=lo&mask
      if(when[(j+1)&mask]===time){mean.x=vx[j];mean.z=vz[j];return mean}
      mean.x=(sumX-X[j]-(t-when[j])*vx[j])/age
      mean.z=(sumZ-Z[j]-(t-when[j])*vz[j])/age
    }
    return mean
  }
  return {begin,over}
}
