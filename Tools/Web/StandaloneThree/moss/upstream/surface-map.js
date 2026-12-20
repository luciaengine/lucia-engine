// WeedsJS 61e89963, copyright 2026 maxliebscher, MIT. See LICENSE.txt.
import {MathUtils} from 'three'
import {random} from './seed.js'

// Bake continuous texture-space slopes. Filtering them with the colour
// avoids the 2 × 2 screen derivative pattern on close surfaces.
export function encodeSlopes(data,n,relief){
  const byte=v=>Math.max(0,Math.min(255,Math.round(v)))
  for(let y=0;y<n;y++)for(let x=0;x<n;x++){
    const i=y*n+x
    const a=relief[y*n+(x+1)%n]-relief[y*n+(x+n-1)%n]
    const b=relief[(y+1)%n*n+x]-relief[(y+n-1)%n*n+x]
    data[4*i+2]=byte(128+216*a)
    data[4*i+3]=byte(128+216*b)
  }
}

// A small, wrapped print of rosettes, crust plates and pores. No model
// UVs are used. Mip levels integrate the fine filaments at a distance.
export function surfacePixels(){
  const size=256,data=new Uint8Array(size*size*4),rng=random(2113)
  const relief=new Float32Array(size*size)
  const cells=Array.from({length:1024},()=>[.124+.752*rng(),.124+.752*rng(),rng()])
  const {smoothstep}=MathUtils
  function patch(u,v,n,crust){
    const x=u*n,y=v*n,i=Math.floor(x),j=Math.floor(y)
    let a=8,b=8,dx=0,dy=0,phase=0
    for(let k=j-1;k<=j+1;k++)for(let l=i-1;l<=i+1;l++){
      const p=cells[((k+n)%n)*32+(l+n)%n]
      const h=l+p[0]-x,t=k+p[1]-y,d=h*h+t*t
      if(d<a){b=a;a=d;dx=h;dy=t;phase=p[2]}
      else if(d<b)b=d
    }
    const r=Math.sqrt(a),rim=Math.sqrt(b)-r
    if(crust){
      const crack=smoothstep(rim,.018,.117)
      const lip=1-smoothstep(Math.abs(rim-.109),0,.072)
      const cup=phase>.646?smoothstep(r,.086,.138):1
      return .089+crack*(.318+.197*phase)*cup+.292*lip
    }
    const angle=Math.atan2(dy,dx)
    const petal=Math.sin(angle*(6+Math.floor(phase*4))+.81*r+phase*6)
    return (.323+.433*smoothstep(petal,-.459,.946)+.211*phase)*(1-.574*smoothstep(r,.274,.677))
  }
  for(let y=0,k=0;y<size;y++)for(let x=0;x<size;x++,k+=4){
    const u=x/size,v=y/size
    const a=6.28318530718*u,b=6.28318530718*v
    const warp=.019*Math.sin(a*2+Math.cos(b*4))+.006*Math.cos(b*7-a*3)
    const pores=rng()-.5
    const mottle=.194*Math.cos(3*a+Math.cos(b*7))+.172*Math.sin(5*b-2*a)
    const grain=.179*pores+.339*mottle
    const moss=MathUtils.clamp(patch(u+warp,v-warp,32,false)+grain,0,1)
    const lichen=MathUtils.clamp(patch(u-warp,v+warp,17,true)+grain,0,1)
    data[k]=255*moss;data[k+1]=255*lichen
    relief[k/4]=.716*moss+.284*lichen
  }
  encodeSlopes(data,size,relief)
  return {data,width:size,height:size}
}
