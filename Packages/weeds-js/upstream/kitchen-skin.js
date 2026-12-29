import {closedRings} from './fruit-hull.js'

const {sin,cos,PI:pi}=Math

// Six shoulder rings terminate exactly at grade. The last of them also
// belongs to the coarse hull. Continue the same skin into the soil only
// in section views. The exposed rings retain their dimensions when the
// crop is young, while the taproot grows down from the shared waist.
export function storageBody(b,h,crown,neck,depth,roots,phase,compact,underground,options={}){
  const {sides=16,lobes=5,ribs=.027,rough=.024,bend=0,streak=0}=options
  const n=compact?6:sides
  const top=neck.map(([t,r,mat])=>[crown.y*(1-t),r,mat])
  const base=h.vec(),tip=h.vec(underground?-bend:0,underground?-depth:-.009,0)
  const bottom=underground?roots.map(([t,r,mat])=>[-depth*t,r,mat]):
    [[-.004,neck.at(-1)[1]*.964,neck.at(-1)[2]]]
  const profile=top.concat(bottom).filter((_,j)=>!compact||j%2)
  const rings=profile.map(([y,r])=>{
    const row=[],u=Math.max(0,-y/depth),t=(crown.y-y)/(crown.y+depth)
    for(let i=0;i<n;i++){
      const a=i*2*pi/n
      const folded=cos(lobes*a+phase+.53*t)*ribs
      const uneven=rough*(.563*sin(3*a+phase+7*t)+.437*sin(7*a-5.31*t))
      const q=r*(1+folded+uneven)
      row.push(h.vec(q*cos(a)-bend*u*u,y,q*sin(a)))
    }
    return row
  })
  const first=b.point(crown,h.vec(0,1,0),profile[0][2],0,0,.644,base,0,-.2)
  b.point(tip,h.vec(0,-1,0),profile.at(-1)[2],1,0,.792,base,0,-.2)
  closedRings(b,crown,tip,rings,first,0,!compact,(j,i,anchor)=>{
    const [y,,mat]=profile[j],row=rings[j]
    const prev=row[(i+n-1)%n],next=row[(i+1)%n]
    const hi=rings[j-1]?.[i]??crown,lo=rings[j+1]?.[i]??tip
    const normal=h.vec().subVectors(next,prev).cross(h.vec().subVectors(lo,hi)).normalize()
    const t=(crown.y-y)/(crown.y+depth),a=i*2*pi/n
    const shade=.887+.18*sin(pi*t)-.186*t+.091*cos(lobes*a+phase+.53*t)+.048*sin(3*a-phase+t)+
      streak*cos(i*3.114+.19*t)
    // At the cut line, one end of the coarse edge belongs to the fixed
    // shoulder. Preserve its half of the midpoint during root growth.
    const hinge=underground&&!compact&&j===neck.length?
      rings[j-1][(i+i%2)%n].clone().multiplyScalar(.5):base
    b.point(row[i],normal,mat,t,1-4*Math.abs(i/n-.5),shade,hinge,anchor?2:0,-.2,anchor??base)
  })
  return tip
}

// Slender laterals have a short horizontal run and a meandering drop.
// The attachment and growth hinge are shared with their parent root.
export function fibre(b,h,base,angle,reach,length,radius,mat,level,joint,anchor=base){
  const path=[base],width=[radius],d=h.direction(angle)
  const sway=length*.129*sin(2.6*angle+.438)
  const steps=level===1?4:6
  for(let i=1;i<=steps;i++){
    const t=i/steps
    const drift=reach*t*(2-t)+.058*length*t*sin(9*t+angle)
    path.push(h.step(base,d,drift,-length*t*(.764+.236*t),t*sway+.049*length*t*sin(12*t-3*angle)))
    width.push(Math.max(.000163,radius*(1-.89*t)**1.213))
  }
  b.stalk(path,width,mat,level,3,-.2,joint,anchor)
}
