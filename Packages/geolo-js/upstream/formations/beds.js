import {stream} from '../geology.js'
import {createVolumeNoise} from '../landscaping-field.js'
import {Shell,clamp,ramp} from './shell.js'

const ridge=(x,w)=>1-ramp(0,w,Math.abs(x))

// A wall is sampled in sediment coordinates. Both faces use the same
// hinges, beds and joints. Bending comes AFTER weathering, so the colour
// and the exposed shelves turn around the hinge together.
export function beds({seed,id,level,form,size:[width,height,depth],root,erosion}) {
  const mesh=new Shell(),fold=form==='fold'
  const profile=stream(seed,id,'beds/profile'),split=stream(seed,id,'beds/joints')
  const pits=stream(seed,id,'beds/cavities')
  const {fbm2,fbm3}=createVolumeNoise(profile()*4294967296)
  const hinge=-.31+.32*profile(),swing=.153+profile()*.047
  const incline=profile()*.09-.05,phase=profile()*6.28,offset=profile()*.04
  const joints=Array.from({length:6},(_,k)=>[(k+.15+.71*split())/3-1,(split()-.5)*.52,.022+.052*split(),.06+.21*split(),split()])
  // Small satellite cells share the roof of a deeper cavity. Radii are
  // chosen in the master plan and never depend on the tessellation.
  const cells=[]
  if(!fold)for(const [row,y] of [.19,.33,.495,.624,.804].entries()){
    const n=[5,9,6,12,8][row]
    for(let i=0;i<n;i++){
      if(pits()<.16)continue
      const x=-.91+1.82*(i+.22+.55*pits())/n
      const a=.91/n*(.61+.56*pits()),b=(.035+.062*pits())*(n===12?.64:1)
      const cy=y+(pits()-.5)*.055
      cells.push([x,cy,a,b,.26+.46*pits()])
      if(pits()>.28)cells.push([x+a*(pits()>.5?.79:-.78),cy+.37*b,a*.51,b*.6,.22+.21*pits()])
    }
  }

  const nx=[112,84,56][level],ny=[64,40,24][level],nz=[8,6,4][level]
  const at=(i,j,k)=>{
    const u=i*2/nx-1,t=j/ny,v=k*2/nz-1
    const base=j===0,edge=Math.abs(u),side=v<0?-1:1
    const s=t+.019*Math.sin(5.5*u+phase)+.009*Math.sin(10*u+5*t)+.014*fbm2(4*u+phase,3*t,3)
    const weather=fbm2(3.1*u+side,5.6*t+phase,3)
    const chip=fbm3(15*u,17*t,2*side,2)
    const lip=ramp(.69,1,edge),top=ramp(.84,1,t)
    let cut=0
    for(const [x,a,w,d,h] of joints){
      const crack=u-x+a*(t-.53)+.025*weather+.008*chip
      cut=Math.max(cut,d*ridge(crack,w)*ramp(h*.69-.18,h*.69+.17,t))
    }
    const bed=s+offset+.004*weather
    const lines=.85*ridge(bed-.24,.034)+ridge(bed-.54,.035)+.74*ridge(bed-.74,.043)
    const fine=Math.sin(81*bed+1.5*Math.sin(19*bed))*.031+.017*Math.cos(bed*148+phase)
    const hard=.54+.29*Math.sin(34*bed)+.16*Math.sin(53*bed+phase)
    let pocket=0,rim=0
    for(const [x,y,a,b,d] of cells){
      if(Math.abs(s-y)>.18||Math.abs(u-x)>.31)continue
      const dx=(u-x+.016*chip+.014*weather)/a,dy=(s-y+.009*chip)/b
      const r=dx*dx+dy*dy*(1+clamp(dy,-.5,.5)*.32)
      const growth=.42+erosion*.87
      pocket=Math.max(pocket,d*(1-ramp(.07,1,r/growth)))
      rim=Math.max(rim,ridge(r/growth-1,.52))
    }
    const wear=.32+.68*erosion
    const hollow=pocket*wear*(1-.46*lip)
    // Keep an intact core even if two opposing hollows line up.
    const strata=(.14*(hard-.47)+wear*(fine-.145*lines))*(1-.61*lip)
    const end=1-ramp(.63,1,edge)*(.28+.09*weather)
    const wall=clamp((.9+.20*weather+.059*chip+strata-.21*top-
      wear*1.32*cut+.034*rim-hollow)*end,.255,1.12)
    const waist=1-.12*t-.186*top-.017*lines*wear+.037*Math.sin(11*t+phase)
    const X=u*waist+.064*Math.sin(4.5*t+phase)+.088*t+.026*v
    const x=X*width*.5,z=depth*.5*v*wall
    // The fold's wavelength and dip vary along strike. The vertical map
    // stays monotone at either extreme of the erosion slider.
    const bend=fold?swing*Math.tanh(1.37*Math.cos((X-hinge)*5.35+.15*t))+.09*X:
      .043*X+.024*Math.sin(4.2*X+phase)
    const summit=.944-.131*ramp(.42,.98,Math.abs(X))+.079*fbm2(4*X,phase,3)
    const y=base?-root:height*(t*summit+(bend+incline*X)*t*(2.44-1.75*t))
    const shade=clamp(1+.15*weather+.12*chip-.31*wear*lines-.76*cut-1.03*hollow+.09*rim,.4,1.24)
    const cream=clamp(.67*ridge(bed-.369,.078)+.91*ridge(bed-.707,.041)+.62*ridge(bed-.86,.081)+.32*hard)
    const tint=fold?[1.08+cream*.256,.841+.61*cream,.93+.69*cream]:[1.28+.17*cream,1.01+.41*cream,.79+.48*cream]
    return mesh.vertex([x,y,z],tint.map(c=>c*shade),[x,base?-root:height*s+.085*x-.04*z,z])
  }

  mesh.body(()=>{
    const rings=[],caps=[]
    for(let j=0;j<=ny;j++){
      // Both caps reuse the perimeter vertices, including all four corners.
      const grid=j===0||j===ny?Array.from({length:nz+1},(_,k)=>
        Array.from({length:nx+1},(_,i)=>at(i,j,k))):null
      const add=(i,k)=>grid?grid[k][i]:at(i,j,k)
      const ring=[]
      for(let i=0;i<nx;i++)ring.push(add(i,0))
      for(let k=0;k<nz;k++)ring.push(add(nx,k))
      for(let i=nx;i>0;i--)ring.push(add(i,nz))
      for(let k=nz;k>0;k--)ring.push(add(0,k))
      rings.push(ring)
      if(grid)caps.push(grid)
    }
    // Only the 29 shared columns can own the summit. Intermediate
    // columns follow the same beds but cannot displace this landmark.
    let summit=-Infinity
    for(let i=0;i<=nx;i+=nx/28){
      const k=caps[1][nz/2][i]
      summit=Math.max(summit,mesh.positions[3*k+1])
    }
    for(let k=0;k<=nz;k++)for(let i=0;i<=nx;i++)if(k!==nz/2||i%(nx/28)){
      const p=3*caps[1][k][i]+1
      mesh.positions[p]=Math.min(mesh.positions[p],summit-.002*height)
    }
    mesh.loft(rings)
    for(const [up,grid] of caps.entries())for(let k=0;k<nz;k++)for(let i=0;i<nx;i++){
      const a=grid[k][i],b=grid[k][i+1],c=grid[k+1][i+1],d=grid[k+1][i]
      if(up){mesh.face(a,d,c);mesh.face(a,c,b)}
      else {mesh.face(a,b,c);mesh.face(a,c,d)}
    }
  })
  return mesh
}
