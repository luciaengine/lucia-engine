// Shared folded surfaces and inflorescences. All dimensions in local metres.
const pi=Math.PI, turn=pi*2

// A folded lanceolate blade. The arch and twist bring the underside into
// view as a leaf bends out of a wet verge or over its neighbour.
export function blade(b,h,base,angle,length,rise,width,mat,level,arch,phase,teeth=0,steps=6){
  const {vec,direction,step,across}=h,d=direction(angle),side=across(d)
  const roll=.48*Math.sin(phase*3.47)+.15
  for(let j=0;j<=steps;j++){
    const t=j/steps,lift=Math.sin(pi*t),pinch=.025+.975*lift**.72
    const w=width*.5*pinch*(1+teeth*(j%2?1:-1))
    const fold=roll+.38*Math.sin(phase+t*4),slope=(rise+arch*pi*Math.cos(pi*t))/length
    const center=step(base,d,length*t,rise*t+arch*lift,length*.074*Math.sin(phase)*t*t)
    const n=vec(-d.x*slope,1,-d.z*slope).addScaledVector(side,-fold).normalize()
    let k
    for(const s of [-1,0,1]){
      const point=center.clone().addScaledVector(side,s*w)
      point.y+=w*(s*fold+(s?-.13:.16))
      const face=n.clone().addScaledVector(side,.44*s).normalize()
      const id=b.point(point,face,mat,t,s,(.76+.27*t)*(s?.91:1.13),base,level,-.2)
      if(s===-1)k=id
    }
    if(j)b.strip(k,3,level)
  }
}

// A lobed core carries the colour of the cluster through the lowest tier.
// More detailed rings and petals are attached to this very same centre.
export function tuft(b,h,center,radius,depth,mat,tier,phase,count=6,birth=.23,joint=center){
  const {vec,direction}=h,up=vec(0,1,0)
  const top=b.point(center.clone().addScaledVector(up,depth),up,mat,1,0,1.08,joint,tier,birth)
  const base=b.point(center.clone().addScaledVector(up,-depth*.78),vec(0,-1,0),mat,0,0,.62,joint,tier,birth)
  for(let i=0;i<count;i++){
    const a=phase+i*turn/count,d=direction(a)
    const v=center.clone().addScaledVector(d,radius*(.95+.13*Math.cos(i*4.01+phase)))
    v.y+=depth*.36*Math.sin(2.4*i+phase)
    b.point(v,d.clone().addScaledVector(up,.58).normalize(),mat,.52,0,.88+.13*Math.sin(i+phase),joint,tier,birth)
  }
  for(let i=0;i<count;i++){
    const a=base+1+i,c=base+1+(i+1)%count
    b.triangle(top,c,a,tier);b.triangle(base,a,c,tier)
  }
}

export function floret(b,h,center,normal,radius,mat,tier,phase,core,count=6,birth=.23){
  const {vec}=h,n=normal.clone().normalize()
  const u=vec().crossVectors(n,Math.abs(n.y)>.9?vec(1,0,0):vec(0,1,0)).normalize()
  const v=vec().crossVectors(n,u)
  for(let i=0;i<count;i++){
    const a=phase+i*turn/count
    const d=u.clone().multiplyScalar(Math.cos(a)).addScaledVector(v,Math.sin(a))
    const side=vec().crossVectors(n,d)
    const rim=center.clone().addScaledVector(d,radius*.54).addScaledVector(n,radius*.18)
    const tip=center.clone().addScaledVector(d,radius).addScaledVector(n,radius*(.33+.13*Math.cos(a*2)))
    const k=b.point(center,n,mat,0,0,.73,center,tier,birth)
    for(const s of [-1,1]){
      const p=rim.clone().addScaledVector(side,s*radius*.206)
      b.point(p,n.clone().addScaledVector(side,s*.28).normalize(),mat,.57,s,.95,center,tier,birth)
    }
    b.point(tip,n.clone().addScaledVector(d,-.28).normalize(),mat,1,0,1.08,center,tier,birth)
    b.triangle(k,k+1,k+3,tier);b.triangle(k,k+3,k+2,tier)
  }
  if(core){
    const c=center.clone().addScaledVector(n,.13*radius)
    const k=b.point(c.clone().addScaledVector(n,radius*.18),n,core,.7,0,1.12,center,tier,birth)
    for(let i=0;i<5;i++){
      const a=i*turn/5,p=c.clone().addScaledVector(u,radius*.23*Math.cos(a)).addScaledVector(v,radius*.23*Math.sin(a))
      b.point(p,n,core,.42,0,.9,center,tier,birth)
    }
    b.fan(k,5,tier)
  }
}

// Flower heads share an oriented frame, so the open petals can turn
// toward the light or hang over a sill.
export function planeFrame(h,normal){
  const n=normal.clone().normalize()
  const u=h.vec().crossVectors(n,Math.abs(n.y)>.915?h.vec(1,0,0):h.vec(0,1,0)).normalize()
  const v=h.vec().crossVectors(n,u)
  return {n,ray:a=>u.clone().multiplyScalar(Math.cos(a)).addScaledVector(v,Math.sin(a))}
}

// A broad blade with a cupped centre, a radial crease and an uneven rim.
// The marked ring follows the fold instead of floating above the leaf.
export function fanLeaf(b,h,base,normal,radius,mat,level,phase,options={}){
  const {n,ray}=planeFrame(h,normal)
  const {lobes=0,band=null,aspect=1,teeth=.066,
    count=lobes?lobes*3:9,fold=.26,point=.0,pleat=0}=options
  const forward=ray(phase),side=ray(phase+pi*.5)
  const center=pleat?base:base.clone().addScaledVector(n,radius*.14)
  const rim=pleat&&level<2?[]:null
  const core=b.point(center,n,mat,.5,0,1.04,base,level,-.2)
  const rings=band?[.48,.67,1]:[1]
  let last
  for(const t of rings){
    const first=last===undefined?core+1:last+count
    for(let i=0;i<count;i++){
      const a=i*turn/count,co=Math.cos(a),si=Math.sin(a)
      const wave=pleat?.877+.123*Math.cos(a*lobes):lobes?.81+.19*Math.cos(a*lobes):1
      const len=t*radius*(1+t*(wave-1+teeth*Math.cos(a*7+phase)+point*co))
      const p=base.clone().addScaledVector(forward,co*len*aspect).addScaledVector(side,si*len)
      p.addScaledVector(n,radius*(.14*(1-t)-fold*co*co*t*t+.115*t*Math.sin(a*3+phase)))
      const face=n.clone().addScaledVector(forward,co*.38).addScaledVector(side,.44*si).normalize()
      // In a pleated leaf the band follows the same flutes as the rim.
      if(pleat){
        const lift=.51*Math.cos(a*lobes)+Math.sin(a*2+phase)
        const slope=pleat*t*(.51*lobes*Math.sin(a*lobes)-2*Math.cos(a*2+phase))
        p.addScaledVector(n,radius*(pleat*t*t*lift-.14))
        face.addScaledVector(forward,-si*slope).addScaledVector(side,co*slope).normalize()
      }
      if(rim&&t===1)rim.push({p,face})
      const pigment=band&&t===.67?band:mat
      const shade=(.85+.11*co+.064*Math.sin(a*5+phase))*(i%3===0?1.13:1)
      b.point(p,face,pigment,.5+.5*co*t,si*t,shade,base,level,-.2)
    }
    if(last===undefined)b.fan(core,count,level)
    else for(let j=0;j<count;j++){
      const k=(j+1)%count
      b.triangle(last+j,first+j,first+k,level)
      b.triangle(last+j,first+k,last+k,level)
    }
    last=first
  }
  // Soften the two shoulders of each lobe, leaving the notch open.
  // The added facets fold back into the existing rim at mid distance.
  if(rim)for(let i=0;i<count;i++){
    const a=turn*(i+.5)/count
    if(Math.cos(a*lobes)<0)continue
    const l=rim[i],j=(i+1)%count,r=rim[j]
    const anchor=l.p.clone().lerp(r.p,.5)
    const p=anchor.clone().lerp(base,-.091).addScaledVector(n,pleat*radius*.34)
    const face=l.face.clone().lerp(r.face,.5).normalize()
    const v=b.point(p,face,mat,.5+.5*Math.cos(a),Math.sin(a),.97,base,2,-.2,anchor)
    b.triangle(last+i,v,last+j,2)
  }
}

// A small round or ovoid body, closed at both poles.
export function berry(b,h,center,r,elongation,mat,level,birth,joint=center,sides=5,roundCaps=false){
  const {vec,direction}=h,up=vec(0,1,0)
  const k=b.point(center.clone().addScaledVector(up,r*elongation),up,mat,1,0,1.16,joint,level,birth)
  b.point(center.clone().addScaledVector(up,-r*elongation),vec(0,-1,0),mat,0,0,.62,joint,level,birth)
  const rings=sides<7?2:sides<9?4:sides<12?6:9
  // At a distance each end of a berry is a single fan. A second ring
  // rolls out of that fan only in close views. Its edge anchors keep
  // the fruit closed, even while the whole cluster is being picked.
  if(roundCaps&&(rings!==4||level!==0))throw new Error('Invalid berry profile')
  for(let j=0;j<rings;j++){
    const cap=roundCaps&&(j===0||j===3)
    const latitude=roundCaps?(j<2?-1:1)*(cap?.977:.393):pi*((j+1)/(rings+1)-.5)
    const t=Math.sin(latitude),w=Math.cos(latitude)
    for(let i=0;i<sides;i++){
      const a=turn*i/sides,d=direction(a)
      const p=center.clone().addScaledVector(d,r*w).addScaledVector(up,t*r*elongation)
      const normal=d.clone().multiplyScalar(w).addScaledVector(up,t/elongation).normalize()
      const anchor=cap?center.clone().addScaledVector(d,r*Math.cos(.393)*.5)
        .addScaledVector(up,Math.sign(t)*r*elongation*(1+Math.sin(.393))*.5):joint
      b.point(p,normal,mat,.5+.48*t,Math.sin(a),.89+.21*t,joint,cap?2:level,birth,anchor)
    }
    const start=k+2+j*sides
    for(let i=0;i<sides;i++){
      const a=start+i,c=start+(i+1)%sides
      const tier=roundCaps&&j!==2?2:level
      if(j===0)b.triangle(k+1,a,c,tier)
      else{
        b.triangle(a-sides,a,c-sides,tier)
        b.triangle(c-sides,a,c,tier)
      }
      if(j===rings-1)b.triangle(k,c,a,tier)
      if(roundCaps&&j===1)b.coarseTriangle(k+1,a,c)
      if(roundCaps&&j===2)b.coarseTriangle(k,c,a)
    }
  }
}
