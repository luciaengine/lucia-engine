import { clamp, signs, stations, cedar, walnut, ash } from './frame.js'
import { sail } from './garden.js'

const tau=Math.PI*2

function sand(f,ring,top,bottom){
  const n=ring.length
  const pad=ring.map(([x,z])=>[x,top,z])
  const base=ring.map(([x,z])=>[x,bottom,z])
  const faces=[]
  for(let i=0;i<n;i++){
    const j=(i+1)%n
    const cap=[[0,top,0],pad[j],pad[i]]
    faces.push(cap,[[0,bottom,0],base[i],base[j]],[pad[i],pad[j],base[j],base[i]])
    f.surface('sand',cap)
  }
  f.sheet('sand',faces,0xe3bc7d,'sand',false)
}

function round(f,a,b,y,h,base){
  // Spacing follows the ellipse by arc length. A long oval still has
  // evenly spaced palisades on the short, tightly turning ends.
  const at=t=>[a*Math.cos(t),b*Math.sin(t)]
  const table=stations(0,tau,512).map(at)
  const sums=[0]
  for(let i=1;i<table.length;i++)sums.push(sums.at(-1)+Math.hypot(table[i][0]-table[i-1][0],table[i][1]-table[i-1][1]))
  const count=4*Math.ceil(sums.at(-1)/.49),pitch=sums.at(-1)/count
  const r=pitch*.495
  const ring=[]
  let index=1
  for(let i=0;i<count;i++){
    const s=i*pitch
    while(sums[index]<s)index++
    const t=(index-1+(s-sums[index-1])/(sums[index]-sums[index-1]))*tau/512
    const [x,z]=at(t)
    const p=f.tube('palisade',[[x,f.foot(x,z,.074),z],[x,y+.01*Math.sin(i*18),z]],r,i%3===0?ash:cedar,'wood',f.low?6:11)
    p.index=i
    ring.push([x*(a-r*.57)/a,z*(b-r*.57)/b])
  }
  sand(f,ring,y-.28*h,base-.035)
}

// A rising bow and stern share the same stations in every strake. The
// lap between courses follows the sheer line all the way to the stem.
function hull(f,a,b,y,h,base){
  const count=f.low?36:72
  const section=(i,offset)=>{
    const t=tau*(i%count)/count,u=Math.cos(t)
    const x=(a+offset)*u,z=(b+offset)*Math.sin(t)*(1-.18*u)
    const sheer=y+Math.pow(Math.abs(u),7)*(u>0?.27:.22)
    return {x,z,sheer}
  }
  function strake(i,layer,cap){
    const j=i+1
    const edge=(k,out,top)=>{
      const {x,z,sheer}=section(k,(out?1:-1)*(cap?.068:.046))
      const q=cap?sheer+(top?.045:0):base-.055+(sheer-base+.055)*(layer+(top?1:0))/3
      return [x,q,z]
    }
    const a=edge(i,0,1),b=edge(j,0,1),c=edge(j,1,1),d=edge(i,1,1)
    const A=edge(i,0,0),B=edge(j,0,0),C=edge(j,1,0),D=edge(i,1,0)
    return [[a,b,c,d],[A,D,C,B],[a,A,B,b],[d,c,C,D]]
  }
  const spans=6
  for(let k=0;k<4;k++)for(let j=0;j<spans;j++){
    const faces=[]
    for(let i=j*count/spans;i<(j+1)*count/spans;i++)faces.push(...strake(i,k,k===3))
    const [first,firstBottom]=faces,last=faces.at(-4),lastBottom=faces.at(-3)
    faces.push([first[0],first[3],firstBottom[1],firstBottom[0]],[last[2],last[1],lastBottom[3],lastBottom[2]])
    f.sheet(k===3?'gunwale':'hull-plank',faces,k===3?ash:k===1?walnut:cedar,'wood',false)
  }
  const ring=Array.from({length:count},(_,i)=>{const p=section(i,-.039);return [p.x,p.z]})
  sand(f,ring,y-.26*h,base-.032)
  for(const s of signs){
    const x=s*(a+.101)
    const endY=y+(s>0?.59:.31)
    f.box('stem',[x,(endY+base)/2,0],[.12,endY-base,.121],walnut)
    if(s<0)f.box('stem-cap',[x,endY+.017,0],[.165,.034,.165],ash)
    else {
      const curve=stations(0,Math.PI*2.35,f.low?20:42).map(t=>{
        const r=.178-.017*t
        return [x+.178-r*Math.cos(t),endY+r*Math.sin(t),0]
      })
      f.tube('stem-scroll',curve,.042,cedar,'wood',f.low?6:10)
    }
  }
}

export function playSand(f,o,rectangular){
  const shape=o.shape??'box',w=clamp(o.width??2.3,1,5),h=clamp(o.height??.28,.16,.62)
  const {base,bottom}=f.levels(f.L,w)
  const y=base+h
  if(shape==='box')rectangular(f,o)
  else{
    if(shape==='boat'&&f.L<w*1.1)throw new RangeError('The boat length must exceed its beam by at least 10 percent.')
    const outline=shape==='boat'?hull:round
    outline(f,f.L/2-.068,w/2-.068,y,h,bottom)
    f.plan.width=w+.09
  }
  if(o.shade){
    const lift=o.shadeHeight??2.25
    if(!Number.isFinite(lift)||lift<1.9||lift>3.8)throw new RangeError('Set a sandpit shade height of 1.9 to 3.8 m.')
    const inset=shape==='round'?.77:1
    const span=f.L*inset+.36,depth=w*inset+.36
    sail(f,{fabric:o.fabric??'sand',height:lift,rise:.32,sag:.18},span,depth,true)
  }
}
