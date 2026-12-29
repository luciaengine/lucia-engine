import {random} from './seed.js'
import {gardenLeafPixels} from './cabbage.js'

// A blade and a fruit share a sampler, but each uses its own pair of
// channels. Bake broad streaks and small cuticle pores once at creation.
export function producePixels(){
  const map=gardenLeafPixels(),{width:n,data}=map
  const rng=random(0x65b3f1),field=Float32Array.from({length:4096},()=>rng()-.5)
  function noise(x,y){
    const i=Math.floor(x),j=Math.floor(y),a=x-i,b=y-j
    const u=a*a*(3-2*a),v=b*b*(3-2*b)
    const p=(j&63)*64,q=((j+1)&63)*64,k=i&63,l=(i+1)&63
    return (field[p+k]*(1-u)+field[p+l]*u)*(1-v)+(field[q+k]*(1-u)+field[q+l]*u)*v
  }
  const pores=new Float32Array(n*n)
  for(let i=0;i<424;i++){
    const x=3+rng()*(n-6),y=4+rng()*(n-8),r=.48+1.53*rng()**4
    const light=rng()<.41?-.398:.417
    for(let b=Math.floor(y)-2;b<=Math.floor(y)+2;b++){
      for(let a=Math.floor(x)-2;a<=Math.floor(x)+2;a++){
        const d=((a-x)**2+(b-y)**2)/(r*r)
        if(d<1)pores[b*n+a]+=light*(1-d)*(1-d)
      }
    }
  }
  const byte=v=>Math.min(255,Math.max(0,Math.round(v*255)))
  for(let j=0;j<n;j++)for(let i=0;i<n;i++){
    const s=(i+.5)/n,t=(j+.5)/n,k=(j*n+i)*4
    const lateral=noise(s*5.6,t*2.7),peel=s+.021*lateral+.004*Math.sin(16*t+4*s)
    const stria=noise(peel*19,3.8*t)+.487*noise(peel*41,t*5.7)
    const blush=.592*lateral+.347*stria+.15*noise(s*42,t*56)
    const wax=.285*noise(s*81,t*54)+pores[k/4]+(rng()-.5)*.064
    data[k]=Math.min(255,Math.round(.96*data[k]+.773*data[k+2]))
    data[k+1]=Math.min(255,Math.round(data[k+1]+.085*data[k+3]))
    data[k+2]=byte(.5+blush)
    data[k+3]=byte(.5+wax)
  }
  return map
}
