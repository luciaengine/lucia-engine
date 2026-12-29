import {stream} from '../geology.js'
import {createRockNoise} from '../landscaping-field.js'
import {Shell,clamp} from './shell.js'
import {sphere} from './concretion.js'

// Lime that spring water laid down around moss and roots. The plants rotted
// away and left caves, pits and drip stones. Grain is stretched against the
// long side of a form, so that pores stay round when the size is applied.
const forms={
  lump:{stretch:[1,1,1]},
  pillar:{stretch:[.6,1.7,.6]},
  ledge:{stretch:[1.5,.35,1.2]}
}

export function tufa({seed,id,level,form,size,porosity}) {
  const r=stream(seed,id,'tufa'),noise=createRockNoise(Math.floor(r()*1e6)+5),shift=r()*40
  const [sx,sy,sz]=forms[form].stretch,{p:unit,f}=sphere([4,3,2][level])
  const n=(x,y,z,k,at)=>.5+.5*noise.fbm3(x*k*sx+at+shift,y*k*sy+at,z*k*sz+at,1)
  const open=.35+1.3*porosity,points=[],tones=[]
  for(const [x,y,z] of unit) {
    const big=n(x,y,z,1.2,3)-.5,mid=n(x,y,z,2.7,11)-.5
    const cave=Math.max(0,n(x,y,z,4.3,23)-.6)*2.2*open,pit=Math.max(0,n(x,y,z,9,37)-.6)*1.6*open,fine=n(x,y,z,17,53)-.5
    // Resolve only the larger solution pockets in the silhouette. Small
    // pits darken the matrix and are resolved by the material at close range.
    const reach=Math.max(.57,1+.74*big+.45*mid-.34*cave-.055*pit),q=[x*reach,y*reach,z*reach]
    if(form==='pillar') {
      const slim=1.08-.42*(y*.5+.5)+.3*(n(0,y,0,1.35,61)-.5)
      q[0]*=slim;q[2]*=slim;q[1]+=.3*mid*Math.max(0,y)
    }else if(form==='ledge') {
      q[1]=Math.sign(y)*Math.sqrt(Math.abs(y))*(.69+.38*mid+.4*big)-.16*cave+.046*fine
      // Recess the downstream foot below the resistant lip. Preserve a
      // broad continuous back so the ledge can rise directly from a bank.
      const foot=clamp((.02-y)*1.74)
      q[2]-=foot*(.24+.17*mid)*clamp(z+.82)
      q[0]*=1-.14*foot
      if(y<-.15)q[1]-=Math.max(0,n(x,y,z,5,71)-.55)*1.1*(1-.5*Math.hypot(x,z))
    }
    points.push(q)
    const tone=clamp(1-.9*cave-.9*pit+.35*mid+.3*fine,.2,1.2),rust=.5+.5*noise.fbm3(x*1.6+shift,y*1.6,z*1.6,2)
    tones.push([tone*(1.02+.08*rust),tone*(1+.01*rust),tone*(1-.14*rust)])
  }
  // Every tier fills the requested size.
  const low=[0,1,2].map(k=>Math.min(...points.map(q=>q[k]))),high=[0,1,2].map(k=>Math.max(...points.map(q=>q[k])))
  const shell=new Shell()
  shell.body(()=>{
    const ids=points.map((q,k)=>{const v=q.map((c,j)=>((c-low[j])/(high[j]-low[j])-.5)*size[j]);return shell.vertex(v,tones[k],v)})
    for(let k=0;k<f.length;k+=3)shell.face(ids[f[k]],ids[f[k+1]],ids[f[k+2]])
  })
  return shell
}
