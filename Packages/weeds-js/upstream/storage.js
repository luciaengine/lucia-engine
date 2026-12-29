import {random} from './seed.js'
import {fruitHull} from './fruit-hull.js'

const pi=Math.PI,turn=pi*2,golden=2.39996323

// Fine horizontal scars, pores and shallow eyes, packed into a single
// optional linear lookup. The cross section is the only consumer.
export function storagePixels(){
  const width=160,rng=random(2057),data=new Uint8Array(width*width*4)
  const sat=v=>Math.min(1,Math.max(0,v))
  const dots=Array.from({length:19},()=>[rng(),.08+rng()*.843,.716+.917*rng()])
  const mud=Float32Array.from({length:256},()=>rng()-.5)
  function mote(u,t){
    const i=Math.floor(u),j=Math.floor(t),x=u-i,y=t-j
    const a=16*(j&15),b=16*((j+1)&15),k=i&15,l=(i+1)&15
    return (mud[a+k]*(1-x)+mud[a+l]*x)*(1-y)+(mud[b+k]*(1-x)+mud[b+l]*x)*y
  }
  for(let j=0;j<width;j++)for(let i=0;i<width;i++){
    const u=i/width,t=j/width
    const stripe=t*28+Math.sin(7.7*u+31*t)*.207+Math.cos(14*u-17*t)*.128+.13*mote(9*u,4*t)
    const d=stripe-Math.floor(stripe)
    const ring=sat(1-Math.abs(d-.23)*7.2)**2*sat(.83*Math.sin(stripe*1.94+u*6)+.41)
    const grain=rng()-.5
    const fleck=.627*mote(u*9,t*8)+.424*mote(u*23,t*38)+.263*mote(u*57,t*74)
    let dark=0,rim=0
    for(const [x,y,r] of dots){
      const k=((u-x)**2*978+(t-y-.005*Math.cos((u-x)*75))**2*2310)/(r*r)
      if(k<1.6){
        dark=Math.max(dark,sat(1-k*1.41)**1.68)
        rim=Math.max(rim,sat(1-Math.abs(k-.67)*2.12)*(.86+3.1*(t-y)))
      }
    }
    const offset=(i+j*width)*4
    data[offset]=255*sat(ring)
    data[offset+1]=255*sat(.5+grain*.264+fleck*.548-.046*Math.max(0,1.9*t-1))
    data[offset+2]=255*dark
    data[offset+3]=255*rim
  }
  return {data,width,height:width}
}

// Only requested cross sections visit this generator. All sections on
// one plant share the same crown joint, including the potato stolons.
export function storageShape(name,b,rng,h,variant,compact){
  const origin=h.vec(0,.005,0),down=h.vec(0,-1,0)
  const root=10,tuber=11
  const hair=h.paint(0xe4c688,0xbd894d,.16,root)
  const scale=.907+.15*rng()
  const phase=rng()*turn
  if(name==='potato'){
    const stem=h.paint(0xe4cc9b,0xb27f44,.17,root)
    const upper=h.vec(.004,-.043,0),hub=h.vec(-.011,-.102,.009)
    b.stalk([origin,upper,hub],[.012,.013,.006],stem,0,5,-.2,origin)
    const count=5+variant
    for(let i=0;i<count;i++){
      const a=i*golden+phase,d=h.direction(a)
      const start=i%2?hub:upper
      const length=(.087+.021*rng())*scale*(i===count-1?.691:i===0?1.071:.868+.192*Math.sin(i+phase)**2)
      const radius=length*(.337+.094*rng())
      const axis=h.vec(d.x,-.4-.54*rng(),d.z).normalize()
      const end=h.step(origin,d,(i%2?.103:.079)*scale,-.092-.102*(i/count)-.021*rng(),.012*Math.sin(phase+i))
      // Give stolons a shallow horizontal run before they turn down to
      // meet the heel of each tuber. Short laterals start at real nodes.
      const path=[start]
      for(const t of [.22,.49,.763]){
        const arch=Math.sin(pi*t),p=start.clone().lerp(end,t)
        p.y+=arch*(.0072+.011*Math.sin(i+phase))
        p.addScaledVector(h.across(d),arch*(.014*Math.cos(a)-.006))
        path.push(p)
      }
      path.push(end)
      b.stalk(path,[.0034,.00245,.00183,.00238,.00423],stem,0,4,-.2,origin)
      const skin=h.paint(0xe3c992,[0xc99554,0xbd8147,0xddaf71][i%3],.09,tuber)
      const profile=[[.035,.446],[.113,.763],[.235,.923],[.418,1.016],[.591,.997],
        [.712,.971],[.841,.834],[.939,.602],[.987,.334]]
      fruitHull(b,h,end,axis,length,profile.map(([t,r])=>[t,r*radius*(1+.067*Math.sin(t*7+a))]),14,skin,-.2,phase+i,
        {refine:true,joint:origin,ribs:.041,lobes:3,rough:.061,bend:.014*Math.cos(a)})
      const k=path[1+i%3]
      const thread=[k,h.step(k,d,.007,-.021,.009),h.step(k,d,-.004,-.042,.016),h.step(k,d,.005,-.065,.024)]
      b.stalk(thread,[.00119,.00089,.00052,.00021],hair,2,3,-.2,origin)
    }
  }else{
    const red=name==='beetroot',sugar=name==='beet'
    const length=(red?.212:sugar?.335:.264)*scale*(.979+.071*Math.sin(phase+2*variant))
    const radius=(red?.067:sugar?.088:.026)*(.94+.1*rng())
    const profile=red?[[.02,.437],[.069,.773],[.147,.96],[.239,1.018],[.354,.91],[.456,.675],[.559,.243],[.641,.073],[.799,.036],[.86,.014],[.95,.009]]:
      sugar?[[.009,.357],[.038,.676],[.111,.932],[.195,1],[.285,.924],[.417,.698],[.558,.507],[.647,.349],[.743,.238],[.842,.134],[.94,.034]]:
      [[.013,.557],[.044,.918],[.123,1.013],[.245,.944],[.421,.876],[.598,.709],[.739,.594],[.85,.464],[.906,.403],[.947,.288],[.972,.101]]
    const skin=red?h.paint(0x9b3044,0xaa1741,.094,root):sugar?h.paint(0xdac389,0xedc689,.104,root):
      h.paint(0xe8a13f,0xff721b,.138,root)
    const bend=(rng()-.5)*(red?.044:.067)
    const top=red?h.vec(0,.037,0):sugar?h.vec(0,.03,0):origin
    const stations=compact?profile.filter((_,i)=>i%2):profile
    const tip=fruitHull(b,h,top,down,length,stations.map(([t,r])=>[t,radius*r]),compact?6:red||sugar?18:14,skin,-.2,phase,
      {refine:!compact,joint:origin,lobes:sugar?4:5,ribs:sugar?.076:.034,rough:.05,bend})
    if(compact)return
    for(let i=0;i<6;i++){
      const [t,w]=profile[2+(i*3)%7],d=h.direction(phase+i*golden)
      // The local X axis of the downward profile points towards -X.
      const seat=h.step(top,d,w*radius*.78,-length*t)
      seat.x-=bend*t*t
      const amount=(red||sugar?1:.713)*(.74+.46*rng())
      const neck=h.step(seat,d,.013*amount+w*radius*.374,-.016*amount,.004)
      const mid=h.step(neck,d,.01,-.021*amount,.005)
      const end=h.step(mid,d,.004,-.035*amount,-.006)
      const fine=h.step(end,d,-.004,-.015*amount,.004)
      b.stalk([seat,neck,mid,end,fine],[.00181,.00111,.00078,.00042,.00022],hair,i%2?1:2,3,-.2,origin)
      const split=h.step(mid,d,.011,-.013,.012)
      b.stalk([mid,split,h.step(split,d,.011,-.017,.006)],[.00066,.00038,.00019],hair,2,3,-.2,origin)
    }
    const end=h.direction(phase)
    b.stalk([tip,h.step(tip,end,.004,-.012),h.step(tip,end,.006,-.025,-.005),
      h.step(tip,end,.014,-.04,.002)],[.00158,.00097,.00051,.00018],skin,1,3,-.2,origin)
  }
  if(compact||name!=='potato')return
  for(let i=0;i<5;i++){
    const d=h.direction(phase+golden*i)
    const end=h.step(origin,d,.061+.071*rng(),-.108-.069*rng())
    const h1=h.step(origin,d,.039,-.026,.007)
    b.stalk([origin,h1,end],[.00123,.00088,.00033],hair,2,3,-.2,origin)
  }
}

// A tuft of divided carrot leaves. The lower pairs branch more widely.
// Far leaves carry a single fold per side, keeping their full reach.
function carrot(b,h,rng,variant,compact){
  const phase=turn*rng(),base=h.vec(0,-.004,0)
  const greens=[0x3e7731,0x569137,0x7bab39].map(c=>h.paint(c,0xa08c39,.685,h.leaf))
  const stalk=h.paint(0x81a841,0xb7a84e,.36)
  const count=8+variant
  for(let i=0;i<count;i++){
    const rank=i/(count-1),angle=phase+i*golden+(rng()-.5)*.46
    const d=h.direction(angle),s=h.across(d)
    const run=(.196-.147*rank)*(.88+.196*rng())
    const rise=(.176+.21*rank)*(.91+.14*rng())
    const stem=[0,.265,.583,.801,1].map(t=>h.step(base,d,t*run,t*(rise+.18*(1-t)),.011*Math.sin(3*t+i)*t))
    const material=greens[Math.min(2,Math.floor(rank*2+.92*rng()))]
    const nodes=compact?[stem[0],stem[2],stem[4]]:stem
    b.stalk(nodes,nodes.map((p,j)=>.0031-.0024*j/(nodes.length-1)),stalk)
    const segments=compact?5:8
    for(let j=0;j<segments;j++){
      const u=j/(segments-1),f=compact?.65+u*1.29:1.04+u*2.85
      const k=Math.floor(f),p=nodes[k].clone().lerp(nodes[k+1],f-k)
      const up=nodes[k+1].clone().sub(nodes[k]).normalize()
      const normal=h.vec().crossVectors(s,up).normalize()
      for(const sign of [-1,1]){
        const len=(.058-.034*u)*(.931+.133*Math.cos(4*j+i+sign))
        const dir=up.clone().multiplyScalar(.52+.734*u).addScaledVector(s,sign).normalize()
        const side=h.vec().crossVectors(normal,dir).normalize()
        const tip=p.clone().addScaledVector(dir,len).addScaledVector(normal,-.146*len)
        const tier=compact?0:j%2
        const joint=p,clock=.092+.31*rank
        const id=b.point(p,normal,material,0,0,.7,joint,tier,clock)
        b.point(tip,normal,material,1,0,1.13,joint,tier,clock)
        for(const z of [-1,1]){
          const q=p.clone().lerp(tip,.43).addScaledVector(side,(compact?.0129:.0039)*z)
          const edge=b.point(q,normal,material,.45,z,.954,joint,tier,clock)
          b.triangle(id,edge,id+1,tier)
          if(compact)continue
          let root=q,index=edge
          for(let m=0;m<3;m++){
            const start=m===0?p:root,end=m===0?q:tip
            const seat=start.clone().lerp(end,m===0?.73:m===1?.36:.58)
            const leaf=seat.clone().addScaledVector(side,(.012-.0023*m)*z).addScaledVector(dir,.01)
            const lod=m===1?Math.max(1,tier):2
            const v=b.point(leaf,normal,material,.41+.19*m,z,1.052,joint,lod,clock,seat)
            if(m===0)b.triangle(id,v,edge,lod)
            else{
              b.triangle(index,v,id+1,lod)
              index=v;root=leaf
            }
          }
        }
      }
    }
  }
}

function beetroot(b,h,rng,variant,compact){
  const stem=h.paint(0xbb224d,0x7f193d,.36)
  const crown=h.paint(0xa73555,0x9c183d,.13)
  const colors=[0x366742,0x407735,0x688930].map(c=>h.paint(c,0x982e47,.65,h.leaf))
  const root=h.vec(0,-.006,0),center=h.vec(0,.031,0)
  b.stalk([root,h.vec(0,.012,0),center],[.044,.039,.018],crown,0,compact?5:10)
  const phase=turn*rng()
  for(let i=0;i<10+variant;i++){
    const rank=i/(9+variant),a=i*golden+phase+.53*(rng()-.5),d=h.direction(a)
    const rise=(-.004+.166*rank)*(.862+.206*rng()),reach=(.152-.092*rank)*(.91+.182*rng())
    const width=.052+.018*rng(),roll=(rng()-.5)*.879
    const knee=h.step(center,d,.044-.031*rank,.069+.037*rank)
    b.stalk([center,knee],[.0047,.0026],stem)
    const n=compact?3:9,count=compact?3:5
    const ribs=[]
    const mat=colors[i%3]
    for(let j=0;j<=n;j++){
      const t=j/n,w=width*(.033+.967*Math.sin(pi*t)**.586)*(.842+.327*t)
      const p=h.step(knee,d,t*reach,t*(rise+.235*(1-t)),roll*reach*.17*t)
      const tangent=h.step(h.vec(),d,reach,rise+.235*(1-2*t),roll*reach*.17).normalize()
      const side=h.across(d).applyAxisAngle(tangent,roll*t),up=h.vec().crossVectors(side,tangent).normalize()
      let first
      for(let m=0;m<count;m++){
        const s=2*m/(count-1)-1,edge=Math.abs(s)
        const curl=.19*Math.sin(4.723*j+i+s)+.27*Math.cos(2.4*j+i)
        const pos=p.clone().addScaledVector(side,w*s*(1+edge**2*curl*.18))
          .addScaledVector(up,w*(edge*edge*(curl-.17)+.14*(1-edge)))
        const face=up.clone().addScaledVector(side,(.28-curl)*s).normalize()
        const id=b.point(pos,face,mat,t,s,.83+.27*t,knee,0,.075+.24*rank)
        if(!m)first=id
      }
      if(j)b.strip(first,count,0)
      if(!compact)ribs.push({point:p.clone().addScaledVector(up,w*.147),w,side,tangent,up})
    }
    if(!compact){
      // Write the veins after the contiguous surface rings.
      const clock=.075+.24*rank
      const path=ribs.map(o=>o.point)
      b.stalk(path,path.map((p,j)=>.00267-.00236*j/n),stem,1,3,clock,knee)
      for(let j=2;j<n-1;j++)for(const z of [-1,1]){
        const {point,w,side,up,tangent}=ribs[j]
        const end=point.clone().addScaledVector(side,.639*w*z).addScaledVector(tangent,.112*w).addScaledVector(up,-w*.082)
        b.stalk([point,end],[.00086,.00031],stem,2,3,clock,knee)
      }
    }
  }
}

export function leafyRootShape(name,b,rng,h,variant,compact){
  if(name==='carrot')carrot(b,h,rng,variant,compact)
  else beetroot(b,h,rng,variant,compact)
}
