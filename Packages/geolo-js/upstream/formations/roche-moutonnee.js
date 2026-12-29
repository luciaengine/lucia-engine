import {stream} from '../geology.js'
import {createVolumeNoise} from '../landscaping-field.js'
import {clamp,lerp,ramp} from './shell.js'
import {bench} from './bench.js'

// Ice moves from -X to +X. Abrasion rounds and grooves the stoss while
// pressure release opens the joints on the steep, plucked lee.
export function rocheMoutonnee(options) {
  const {seed,id,size:[W,,D],erosion}=options
  const r=stream(seed,id,'roche/plan')
  const noise=createVolumeNoise(Math.floor(stream(seed,id,'roche/field')()*1e6)+71)
  const phase=r()*2*Math.PI,turn=(r()-.5)*.11
  const seams=[]
  for(let v=-1.27;v<1.38;v+=.34+.23*r()) {
    seams.push({v,slope:(r()-.5)*.23,phase:r()*6.28,width:.052+.043*r(),depth:.68+.32*r()})
  }
  const slabs=Array.from({length:seams.length+1},()=>({
    shift:(r()-.5)*.165,tilt:(r()-.5)*.13,
    steps:Array.from({length:3},()=> (r()-.5)*.042),tone:.9+.17*r()
  }))
  const grooves=[]
  for(let v=-1.12;v<1.14;v+=.11+.17*r()) {
    grooves.push({v,start:-1.22+.58*r(),end:.1+.64*r(),width:.037+.056*r(),
      depth:.009+.028*r(),phase:r()*6.28,drift:(r()-.5)*.07})
  }
  const seamAt=(j,u)=>j.v+j.slope*(u-.3)+.019*Math.sin(u*5+j.phase)
  function fracture(u,v) {
    let slab=slabs[0],cut=0
    for(let i=0;i<seams.length;i++) {
      const j=seams[i],d=v-seamAt(j,u),w=j.width*(.8+.4*erosion)
      cut=Math.max(cut,(1-ramp(0,w,Math.abs(d)))*j.depth)
      if(d< -w)break
      const next=slabs[i+1]
      if(d<w) {
        const t=ramp(-w,w,d)
        slab={shift:lerp(slab.shift,next.shift,t),tilt:lerp(slab.tilt,next.tilt,t),
          steps:slab.steps.map((s,k)=>lerp(s,next.steps[k],t)),tone:lerp(slab.tone,next.tone,t)}
        break
      }
      slab=next
    }
    return {slab,cut}
  }
  const lineRamp=(a,b,x)=>{
    const t=clamp((x-a)/(b-a))
    return .72*t+.28*t*t*(3-2*t)
  }
  function sample(u,v) {
    const {slab,cut}=fracture(u,v)
    const side=v-.055*Math.sin(u*2.6+phase)-turn*u
    const shear=noise.fbm2(3.21*u+phase,1.72*v,2)
    const flank=clamp(1-.21*side*side-.81*ramp(.44+.12*shear,1.03,Math.abs(side)),.021,1)
    const rise=.022+.95*ramp(-1.075,.33,u)**.76
    const heights=[.165+.061*erosion+.15*shear,.285+.043*erosion-.06*shear,.425+.041*erosion-.09*shear]
    const starts=[.34,.555,.79],widths=[.093,.116,.084]
    let drop=0,face=0
    for(let k=0;k<3;k++) {
      // Each fractured slab retreats by a different amount. Dip is shared
      // across the face so the ledges remain coherent across the lee.
      const at=starts[k]+slab.shift+slab.tilt*v+slab.steps[k]+.026*v+.047*shear
      const w=widths[k]*(1.18-.48*erosion)
      drop+=heights[k]*lineRamp(at-w*.38,at+w*.62,u)
      face=Math.max(face,(1-ramp(w*.3,w*1.35,Math.abs(u-at))))
    }
    const pluck=ramp(-.12,.43,u)
    const broad=noise.fbm2(u*2.35+phase,v*2.85,3)
    const grain=noise.fbm2(u*10.8,v*12.3+phase,2)
    let groove=0,lip=0
    for(const g of grooves) {
      if(u<=g.start||u>=g.end)continue
      const d=Math.abs(v-g.v-g.drift*u-.021*Math.sin(u*3.4+g.phase))
      const fade=ramp(g.start,g.start+.25,u)*(1-ramp(g.end-.22,g.end,u))
      const line=(1-ramp(0,g.width,d))*fade
      groove+=g.depth*line
      lip=Math.max(lip,(1-ramp(g.width*.7,g.width*1.7,d))*fade-line)
    }
    const stoss=1-.6*ramp(.04,.64,u)
    const exposed=clamp(rise*(1-drop)*flank)
    const height=clamp(exposed+
      flank*((.034+.015*erosion)*broad+.009*grain)*ramp(-1.06,-.72,u)
      -groove*stoss+.005*lip*stoss-(.041+.105*erosion)*cut*pluck
      +.055*(slab.tilt*v+slab.shift)*pluck-.034*cut*flank+.036*shear*pluck,.012,1.15)
    const polish=stoss*(.65+.35*ramp(-.85,.1,u))
    const tone=clamp((.98+.15*broad+.065*grain+.10*polish)
      *(1-.35*groove/.04*stoss)*(1-(.24+.19*erosion)*cut*pluck)
      *lerp(1,slab.tone,pluck),.36,1.4)
    // Fresh fracture faces are cooler than the abraded mineral skin.
    const warm=polish*(.35+.3*noise.fbm2(u*4.5,v*5.2,2))
    return {y:height,color:[tone*(1+.045*warm-.018*face),
      tone*(1+.018*warm),tone*(1-.055*warm+.024*face)]}
  }

  // A rounded, irregular plan mapped from a square keeps the top, sides and
  // buried base connected. Lee joints indent the rim without opening seams.
  function point(u,v) {
    // Smooth both axes through the diagonals. A max-norm corner can turn
    // inside out where a seam crosses the corner of a coarse quad.
    const x=u*Math.sqrt(1-.298*v*v),z=v*Math.sqrt(1-.371*u*u)
    const angle=Math.atan2(z,x)
    const edge=.032*Math.sin(3*angle+phase)+.022*Math.sin(7*angle-phase)
      +.009*Math.cos(11*angle+phase)
    const extent=1+edge*(x*x+z*z)*.81
    const {cut}=fracture(.91,z)
    const indent=(.012+.019*erosion)*ramp(.62,1,x)*cut
    return [(x-indent)*extent,z*extent]
  }

  return bench(options,24,16,(a,b)=>{
    const [u,v]=point(a,b),s=sample(u,v)
    return [u*W*.5,s.y,v*D*.5,s.color]
  },(x,y,z,t)=>{
    const {cut}=fracture(x*2/W,z*2/D),arc=Math.sin(Math.PI*t)
    const scale=1+.037*arc-.035*t*t-.018*cut*arc
    const light=lerp(.96,.72,t)*(1-.22*cut*arc)
    return [scale,[light*1.015,light,light*.985]]
  })
}
