import {fruitHull} from './fruit-hull.js'

const pi=Math.PI,golden=2.39996323

// A single filtered lookup for the waxy leaves of garden vegetables.
// Side veins turn toward the tip. Their branches taper into the margin.
export function gardenLeafPixels(){
  const width=192,data=new Uint8Array(width*width*4)
  const sat=x=>Math.min(1,Math.max(0,x))
  const dist=x=>Math.abs(x-Math.round(x))
  const rib=(x,r)=>sat(1-x/r)**2
  for(let j=0;j<width;j++)for(let i=0;i<width;i++){
    const t=(j+.5)/width,u=(i+.5)*2/width-1,s=Math.abs(u),e=1-t
    const spine=rib(s,.034+.061*e)
    const v=6.9*t-.82*s-1.42*s*s+.081*Math.sin(t*21+u*3)+.133*Math.sign(u)
    const w=dist(v)
    const side=rib(w,.082+.087*e)*(1-.68*s)
    const minor=dist(s*6.79+w*1.52+.08*Math.sin(16*t+u))
    const net=rib(minor,.153)*sat(16*w)*sat(2.27-3.574*w)
    const channels=side*.778+net*.53
    const pocket=Math.sin(pi*w)*Math.sin(pi*minor)
    const grain=.37*Math.cos(41*t+19*u)+.33*Math.sin(64*t-48*u)+.24*Math.sin(182*t+151*u)
    const relief=.443+.16*pocket+.037*grain-.102*rib(dist(v-.097),.135)
    const k=(i+j*width)*4
    data[k]=255*spine
    data[k+1]=255*sat(relief)
    data[k+2]=255*sat(channels)
    data[k+3]=255*sat(8.7*(Math.max(s,t)-.889)+.224*grain)
  }
  return {data,width,height:width}
}

// The lower leaves unfold in a spiral. Their petioles bend away from
// the head first, then turn up to form a shallow cup around it.
export function cabbageShape(b,rng,h,variant,compact){
  const red=variant===2
  const cool=red?[0x486367,0x646374,0x885376]:[0x498465,0x5b9270,0x87a65f]
  const leaves=cool.map(c=>h.paint(c,red?0x754764:0x9cad6d,.52,h.leaf))
  const heart=red?[0x432947,0x67395b,0x804d6f]:[0x517942,0x7d9952,0xa0b667]
  const heads=heart.map((c,i)=>h.paint(c,(red?[0x552d43,0x733559,0x88405f]:[0x659050,0x89a962,0xadc581])[i],.402,h.grain))
  const stem=h.paint(0x719557,0xb4aa62,.31)
  const size=(.957+.086*rng())*(variant===1?.93:1),phase=rng()*2*pi
  const root=h.vec(0,-.01,0),joint=h.vec(0,.035*size,0)
  b.stalk([root,joint],[.038,.033],stem,0,compact?4:8)
  const n=compact?12:14
  for(let i=0;i<n;i++){
    const u=i/(n-1),a=phase+i*golden+.145*Math.sin(i+phase)
    const d=h.direction(a),s=h.across(d)
    const reach=size*(.338-.143*u)*(.959+.057*Math.cos(3.77*i+phase))
    const rise=size*(.021+.211*u*u+.018*Math.sin(i*1.71+phase))
    const arch=.042+.009*u
    const width=size*(.137-.033*u)
    const mat=leaves[Math.min(2,Math.floor(2.42*u+.44*Math.sin(1.71*a)**2))]
    const count=compact?3:11,steps=compact?4:11
    const level=compact?0:i%3
    const base=joint.clone().multiplyScalar(.486+.394*u),birth=.015+.22*u
    for(let j=0;j<=steps;j++){
      const t=j/steps,lift=Math.sin(pi*t),flare=.106+.894*lift**.5*(.622+.826*t)
      const w=width*flare
      const outward=1+.976*u*(1-t)
      const center=h.step(base,d,t*reach*outward,rise*t**1.61+4*t*(1-t)*arch,.04*t*t*Math.sin(phase*3+i))
      const slope=1.61*rise*t**.61+(4-8*t)*arch
      const face=h.vec(-d.x*slope,reach*(1+.976*u*(1-2*t)),-d.z*slope).normalize()
      let first
      for(let m=0;m<count;m++){
        const side=2*m/(count-1)-1,e=Math.abs(side)
        const ripple=Math.sin(6.34*t+i+8*side)+.62*Math.cos(20.3*t-4*side+a)
        const rim=.103*e*e*ripple
        const ridge=.052*Math.cos(3.36*side*pi+t*2.7)*e
        const curl=.251+.287*u
        const p=center.clone().addScaledVector(s,w*side*(1+rim)).addScaledVector(face,
          w*(curl*e*e+rim+ridge+.033*(1-e)))
        p.addScaledVector(d,-.029*e*e*t*t)
        const normal=face.clone().addScaledVector(s,-side*curl*1.74+.23*ripple*e).normalize()
        const shade=(.73+.394*t+.234*e+.046*ripple)*(e===0?1.187:1)
        const k=b.point(p,normal,mat,t,side,shade,base,level,birth)
        if(!m)first=k
      }
      if(j)b.strip(first,count,level)
    }
  }

  const r=size*(compact?1.132:1)*(variant===1?.118:.132),height=r*(variant===1?2.151:1.877)
  const origin=h.vec(0,joint.y+height*.527,0)
  fruitHull(b,h,joint,h.vec(0,1,0),height,[[.048,.449*r],[.22,.821*r],[.531,.98*r],[.848,.697*r],[.967,.331*r]],
    compact?7:13,heads[compact?1:2],.168,phase,{rough:.025})
  if(compact)return
  // Each wrapper sweeps farther round the head than its predecessor.
  // Stop short of the pole so the tips fold into a whorl without
  // crossing through the opposite side.
  for(let i=0;i<10;i++){
    const a=phase+i*golden,u=i/9
    const mat=heads[i<3?0:i<7?1:2]
    const level=i<4?0:i<7?1:2
    const steps=12,count=11
    for(let j=0;j<=steps;j++){
      const t=j/steps,cup=Math.sin(pi*t)**.484
      const alpha=-1.263+t*(1.847+u*.927)
      const width=(.138+cup)*(1.163+.086*Math.cos(a*1.73))
      let first
      for(let m=0;m<count;m++){
        const side=2*m/(count-1)-1,e=Math.abs(side)
        const angle=a+width*side+.782*t*t+.123*t
        const ripple=.023*e*Math.sin(11*side+5*t+a)+.016*Math.sin(15*t+i+side*2.1)*side
        const tilt=alpha-.246*side*side+.049*Math.sin(2.7*side+t*4+i)
        const d=h.direction(angle)
        const axis=d.clone().multiplyScalar(Math.cos(tilt));axis.y=Math.sin(tilt)
        const margin=.021*e**4+.099*t**5*(1-u)+ripple
        const distance=r*(1.282-.239*u-.025*side+.011*(1-e)+margin)
        const p=origin.clone().addScaledVector(axis,distance)
        p.y=origin.y+(p.y-origin.y)*height/(2*r)
        const normal=axis.clone().addScaledVector(h.across(d),-.118*side+.136*Math.sin(t*14+i)*e)
        normal.y-=.285*t**4*(1-u)
        normal.normalize()
        const color=(.52+.512*t+.187*e+.11*t**4+ripple)*(side===0?1.132:1)
        const k=b.point(p,normal,mat,t,side,color,joint,level,.168)
        if(!m)first=k
      }
      if(j)b.strip(first,count,level)
    }
  }
}
