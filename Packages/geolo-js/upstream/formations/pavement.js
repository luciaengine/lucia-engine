import {stream} from '../geology.js'
import {createRockNoise} from '../landscaping-field.js'
import {Shell,clamp,lerp,ramp} from './shell.js'

// A limestone pavement is one exposed bed. Solution widens the joints into
// grikes, leaving broad, tilted clints. The secondary joints stop at the main
// joints; short runnels start on the clints and fade before the next joint.
export function pavement({seed,id,level,size:[W,H,D],root,erosion}) {
  const shell=new Shell(),r=stream(seed,id,'pavement/bed'),noise=createRockNoise(Math.floor(r()*1e6)+19)
  const fracture=stream(seed,id,'pavement/cross-breaks')
  const angle=(r()-.5)*.8,cs=Math.cos(angle),sn=Math.sin(angle)
  const phase=r()*6.28,tilt=(r()-.5)*.10

  // The fracture plan is independent of the sampling grid. Coordinates here
  // describe an 8 by 6 metre bed and are scaled only when vertices are placed.
  const joints=[]
  for(let p=-7;p<7;p+=1.05+r()*.65)joints.push({p,phase:r()*6.28,width:.8+r()*.45,depth:.87+r()*.13})
  const strips=[]
  for(let i=0;i<joints.length-1;i++) {
    const lo=joints[i].p,hi=joints[i+1].p,cuts=[]
    for(let q=-7+r();q<7;q+=.83+r()*1.25)cuts.push({q,phase:r()*6.28,slant:(r()-.5)*.6,width:.73+r()*.5})
    const clints=[]
    for(let j=0;j<cuts.length-1;j++) {
      const a=cuts[j].q,b=cuts[j+1].q,marks=[]
      const count=r()<.27?0:1+Math.floor(r()*2)
      for(let m=0;m<count;m++)marks.push({
        q:lerp(a,b,.2+.6*r()),p:lerp(lo,hi,.18+.64*r()),
        length:(hi-lo)*(.17+.34*r()),slope:(r()-.5)*.55,
        phase:r()*6.28,width:.065+.07*r()
      })
      // Some clints split diagonally between the persistent joints. The
      // offset is bounded so this never makes a narrow wedge at a corner.
      const split=fracture()<.24?{
        q:lerp(a,b,.42+.16*fracture()),
        slope:(fracture()<.5?-1:1)*(.18+.13*fracture())*(b-a)/(hi-lo),
        width:.095+.055*fracture(),depth:.62+.28*fracture(),phase:fracture()*6.28
      }:null
      clints.push({marks,split,lift:(r()-.5)*.12,lean:(r()-.5)*.09,tone:.88+.20*r()})
    }
    strips.push({cuts,clints})
  }

  function sample(x,z) {
    const q=x*cs+z*sn
    // Both families share a slow bend, avoiding straight quarried seams.
    const p=-x*sn+z*cs+.15*Math.sin(q*1.07+phase)+.055*Math.sin(q*2.7-phase)
    let a=0,near=Infinity,primary=0
    for(let i=0;i<joints.length;i++) {
      const j=joints[i],v=j.p+.075*Math.sin(q*1.8+j.phase),d=Math.abs(p-v)
      if(p>=v)a=i
      if(d<near) {
        near=d
        const w=(.095+.14*erosion)*j.width
        primary=(1-ramp(w*.08,w*1.52,d))*j.depth
      }
    }
    a=Math.min(a,strips.length-1)
    const strip=strips[a],cuts=strip.cuts
    let c=0,dist=Infinity,secondary=0
    for(let i=0;i<cuts.length;i++) {
      const j=cuts[i],v=j.q+j.slant*(p-joints[a].p)+.055*Math.sin(3.1*p+j.phase),d=Math.abs(q-v)
      if(q>=v)c=i
      if(d<dist) {
        dist=d
        const w=(.075+.105*erosion)*j.width
        secondary=1-ramp(w*.07,w*1.5,d)
      }
    }
    const clint=strip.clints[Math.min(c,strip.clints.length-1)]
    const intact=ramp(.015,.38,near)*ramp(.012,.30,dist)
    let rill=0
    for(const m of clint.marks) {
      const t=(p-m.p)/m.length
      if(Math.abs(t)>=1)continue
      const path=m.q+m.slope*(p-m.p)+.025*Math.sin(p*8+m.phase)
      const groove=(1-ramp(0,m.width*(.7+.65*erosion),Math.abs(q-path)))*(1-ramp(.25,1,Math.abs(t)))
      rill=Math.max(rill,groove)
    }
    rill*=intact
    let split=0
    if(clint.split) {
      const s=clint.split,mid=(joints[a].p+joints[a+1].p)*.5
      const d=Math.abs(q-s.q-s.slope*(p-mid)-.025*Math.sin(p*4+s.phase))
      split=(1-ramp(0,s.width*(.85+.65*erosion),d))*s.depth*
        ramp(0,.12,near)*ramp(0,.15,dist)
    }
    const broad=noise.fbm2(x*.65+phase,z*.65,3)
    const grain=noise.fbm2(x*3.1+11,z*3.1-7,2)
    const cut=Math.max(primary,secondary*.79,split)
    const top=.83+tilt*x/4+.105*broad+(.012+.028*erosion)*grain+
      intact*(clint.lift+clint.lean*(q-cuts[Math.min(c,cuts.length-1)].q))-
      (.52+.21*erosion)*cut-(.035+.13*erosion)*rill
    // Wet interiors stay dark while the exposed tops bleach in the sun.
    const shade=(1-.64*cut)*(1-.32*rill)*lerp(1,clint.tone,intact)*(1+.12*broad+.09*grain)
    return {y:H*Math.max(.035,top),color:[shade*1.025,shade*1.015,shade*.97],cut}
  }

  // A rounded, irregular perimeter gives the bed an exposed natural margin.
  // The grid remains connected across every joint and cannot leave gaps.
  function point(u,v) {
    // Radial scaling must increase all the way to the exposed rim. Sample
    // its variations by direction only, so no steep noise slope can turn
    // a triangle of the bedding plane upside down.
    const m=Math.max(Math.abs(u),Math.abs(v))
    if(m===0)return [0,0]
    const x=u/m,z=v/m
    const radius=1/(x**4+z**4)**.25
    const angle=Math.atan2(v,u)
    const edge=1+.054*Math.sin(5*angle+phase)+.037*Math.sin(8*angle-phase)+.021*Math.cos(13*angle+phase)
    const extent=lerp(1,edge*radius,m*m)
    return [4*u*extent,3*v*extent]
  }
  const stride=3-level,nx=44*stride,nz=32*stride
  shell.body(()=>{
    const grid=[]
    let peak=-Infinity
    for(let j=0;j<=nz;j++) {
      const row=[]
      for(let i=0;i<=nx;i++) {
        const u=2*i/nx-1,v=2*j/nz-1
        const [x,z]=point(u,v),s=sample(x,z)
        // Let fractures run into a low rock skirt. A sliver cut between
        // a deep grike and the outer rim must not become a free blade.
        const margin=ramp(.785,1,Math.max(Math.abs(u),Math.abs(v)))
        s.y*=1-margin*(.542+.16*noise.fbm2(x*1.7,z*1.7,2))
        if(i%stride===0&&j%stride===0)peak=Math.max(peak,s.y)
        row.push(shell.vertex([x*W/8,s.y,z*D/6],s.color,[x,s.y,z]))
      }
      grid.push(row)
    }
    // The highest clint belongs to the coarse survey. Additional grooves
    // and chips cut below it on the finer tiers.
    for(let j=0;j<=nz;j++)for(let i=0;i<=nx;i++)if(i%stride||j%stride){
      const k=3*grid[j][i]+1
      shell.positions[k]=shell.source[k]=Math.min(peak-H*.001,shell.positions[k])
    }
    for(let j=0;j<nz;j++)for(let i=0;i<nx;i++) {
      const a=grid[j][i],b=grid[j][i+1],c=grid[j+1][i],d=grid[j+1][i+1]
      // Alternating diagonals reduce directional artefacts in the rills.
      if((i+j)%2){shell.face(a,c,b);shell.face(b,c,d)}
      else {shell.face(a,c,d);shell.face(a,d,b)}
    }
    const rim=[...grid[0],...grid.slice(1).map(row=>row[nx]),
      ...grid[nz].slice(0,nx).reverse(),...grid.slice(1,nz).reverse().map(row=>row[0])]
    let previous=rim
    const depths=level===0?[.06,.15,.28,.43,.61,.8,1]:level===1?[.12,.32,.6,1]:[.22,.56,1]
    for(const t of depths) {
      const next=rim.map(k=>{
        const at=3*k,x=shell.positions[at],y=shell.positions[at+1],z=shell.positions[at+2]
        // Thin recessed bedding seams wrap the outside below the clints.
        const h=lerp(y,-root,t),bed=h/H+.048*x/W*8-.035*z/D*6
        const seam=Math.pow(.5+.5*Math.cos(bed*25+phase),10)*Math.sin(Math.PI*t)
        const sc=1+.025*Math.sin(Math.PI*t)-.055*seam-.055*t*t
        const shade=lerp(.98,.75,t)*(1-.29*seam)
        return shell.vertex([x*sc,h,z*sc],[shade*1.03,shade*1.01,shade*.96],[x*8/W,h,z*6/D])
      })
      for(let k=0;k<rim.length;k++) {
        const l=(k+1)%rim.length
        shell.face(previous[k],previous[l],next[k]);shell.face(next[k],previous[l],next[l])
      }
      previous=next
    }
    const bottom=shell.vertex([0,-root,0],[.74,.73,.7])
    for(let k=0;k<previous.length;k++)shell.face(bottom,previous[k],previous[(k+1)%previous.length])
  })
  return shell
}
