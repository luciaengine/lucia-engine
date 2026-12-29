// Closed profiles share one stem joint and one harvest clock, including
// the small lobes of a pepper and the ridges of an underground taproot.
// Each station carries an axial fraction and a radius in local metres.
const tau=Math.PI*2

export function fruitHull(b,h,base,axis,length,profile,sides,material,birth,phase,options={}){
  const {joint=base,level=0,lobes=0,ribs=0,bend=0,flute=0,rough=0,refine=false}=options
  const side=h.vec().crossVectors(axis,Math.abs(axis.y)>.9?h.vec(0,0,1):h.vec(0,1,0)).normalize()
  const across=h.vec().crossVectors(axis,side)
  const tip=base.clone().addScaledVector(axis,length).addScaledVector(side,bend)
  const first=b.point(base,axis.clone().negate(),profile[0][2]??material,0,0,.71,joint,level,birth)
  b.point(tip,axis,profile.at(-1)[2]??material,1,0,.693,joint,level,birth)
  const rings=[]
  for(const [t,r] of profile){
    const row=[]
    for(let i=0;i<sides;i++){
      const a=i*tau/sides
      const lobe=Math.cos(a*lobes+phase+.22*t)
      const uneven=Math.sin(3*a+phase+5*t)*.58+Math.sin(7*a-4.3*t)*.42
      const radius=r*(1+ribs*lobe*(.86+.25*Math.cos(t*tau))+rough*uneven)
      const drop=length*(t+flute*lobe*(t-.5))
      const p=base.clone().addScaledVector(axis,drop)
        .addScaledVector(side,radius*Math.cos(a)+bend*t*t)
        .addScaledVector(across,radius*Math.sin(a))
      row.push(p)
    }
    rings.push(row)
  }
  closedRings(b,base,tip,rings,first,level,refine,(j,i,anchor)=>{
    const row=rings[j],t=profile[j][0]
    const prev=row[(i+sides-1)%sides],next=row[(i+1)%sides]
    const low=rings[j-1]?.[i]??base,high=rings[j+1]?.[i]??tip
    const normal=h.vec().subVectors(next,prev).cross(h.vec().subVectors(high,low)).normalize()
    const a=i*tau/sides
    const bright=.936-.352*t+.274*Math.sin(t*Math.PI)
    const light=bright+.052*Math.cos(lobes*a+phase)+.041*Math.sin(3*a-phase+t)
    // A folded circumference keeps an even texel density on either
    // cheek, including the shoulders. No extra vertices at a seam.
    const u=i/sides
    b.point(row[i],normal,profile[j][2]??material,t,1-4*Math.abs(u-.5),light,joint,anchor?2:level,birth,anchor??joint)
  })
  return tip
}

// The cap vertices at first and first + 1 have already been written.
// The emitter appends one vertex per sample with the supplied anchor.
export function closedRings(b,base,tip,rings,first,level,refine,emit){
  const sides=rings[0].length
  // In the close tier each quadrilateral of the coarser rings is
  // divided in two along both axes. Extra vertices settle on the actual
  // coarser edge (including its diagonal) before the index range changes.
  if(refine&&(sides%2||rings.length%2!==1||level))throw new Error('Invalid subdivision grid')
  const tier=refine?2:level
  for(const [j,row] of rings.entries()){
    const k=first+2+j*sides
    for(let i=0;i<sides;i++){
      let anchor
      if(refine){
        if(!(j%2)){
          const from=rings[j-1]?.[(i+i%2)%sides]??base
          const to=rings[j+1]?.[i-i%2]??tip
          anchor=from.clone().lerp(to,.5)
        }else if(i%2)anchor=row[i-1].clone().lerp(row[(i+1)%sides],.5)
      }
      emit(j,i,anchor)
    }
    for(let i=0;i<sides;i++){
      const v=k+i,w=k+(i+1)%sides
      if(!j)b.triangle(first,w,v,tier)
      else{
        b.triangle(v-sides,w-sides,v,tier)
        b.triangle(w-sides,w,v,tier)
      }
      if(j===rings.length-1)b.triangle(first+1,v,w,tier)
      if(!refine||j%2===0||i%2)continue
      const next=k+(i+2)%sides
      if(j===1)b.coarseTriangle(first,next,v)
      else{
        b.coarseTriangle(v-2*sides,next-2*sides,v)
        b.coarseTriangle(next-2*sides,next,v)
      }
      if(j===rings.length-2)b.coarseTriangle(first+1,v,next)
    }
  }
}
