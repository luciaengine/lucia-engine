import {stream} from '../geology.js'
import {createVolumeNoise} from '../landscaping-field.js'
import {lerp,ramp} from './shell.js'
import {bench} from './bench.js'

// Meltwater carries stones round a confined eddy. Each eddy drills a basin
// into the same basalt bench, leaving a smooth floor and a steep, fluted wall.
export function potholes(options) {
  const {seed,id,size:[W,H,D],erosion}=options
  const plan=stream(seed,id,'potholes/eddies')
  const noise=createVolumeNoise(Math.floor(plan()*1e6)+31)
  const phase=plan()*Math.PI*2,turn=(plan()-.5)*.24,ct=Math.cos(turn),st=Math.sin(turn)
  // The large pool has had the longest to drill. The smaller pools occupy
  // different levels of the bed and have their own axes of circulation.
  const pockets=[
    [-1.35,.04,1.42,.84,.105], [-.36,-.65,.87,1.18,.149],
    [2.08,.38,1.16,.85,.132], [2.67,-.16,.72,1.11,.172],
    [-2.79,-1.63,.69,.79,.27], [.52,1.73,.46,1.16,.32],
    [3.81,1.91,1.15,.84,.19]
  ].map(([x,z,r,aspect,floor])=>{
    const X=x*ct-z*st+(plan()-.5)*.16,Z=x*st+z*ct+(plan()-.5)*.16
    const a=plan()*Math.PI,rx=r*(.94+.12*plan()),az=aspect*(.97+.06*plan())
    return {x:X,z:Z,r:rx,aspect:az,c:Math.cos(a),s:Math.sin(a),floor,
      phase:plan()*Math.PI*2,spin:plan()<.5?-1:1,lip:.65+.35*plan()}
  })
  const plucks=Array.from({length:5},(_,i)=>({
    a:(i+.2+.5*plan())*Math.PI*2/5+phase,w:.128+.12*plan(),d:.048+.064*plan()
  }))

  function footprint(u,v) {
    const x=5*u*(.25+.75*Math.sqrt(1-v*v/2))
    const z=3.5*v*(.25+.75*Math.sqrt(1-u*u/2))
    const a=Math.atan2(z/3.5,x/5),m=Math.hypot(x/5,z/3.5)
    let edge=.055*Math.sin(3*a+phase)+.023*Math.sin(5*a-phase)+.012*Math.sin(9*a+phase)
    for(const n of plucks) {
      const d=Math.atan2(Math.sin(a-n.a),Math.cos(a-n.a))
      edge-=n.d*(.35+.65*erosion)*Math.exp(-((d/n.w)**2))
    }
    const scale=1+edge*ramp(.3,1,m)
    return [x*scale,z*scale]
  }

  function surface(x,z,m) {
    const broad=noise.fbm2(x*.49+phase,z*.49,3)
    const grain=noise.fbm2(x*2.35+9,z*2.35-8,3)
    const first=z-.18*x+.82+.17*broad+.061*grain
    const second=x+.44*z-.99+.21*broad+.046*grain
    const band=(d,w)=>ramp(w,0,Math.abs(d))
    const joint=Math.max(band(first,.26),.8*band(second,.24),.82*band(first-2.67,.17))
    const block=.084*ramp(-.31,.1,first)-.085*ramp(-.29,.19,second)
    let y=.84+.037*x/5+.09*z/3.5+.156*broad+(.023+.024*erosion)*grain+block-.105*joint
    const crown=y
    let cut=0,wet=0,lip=0,spiral=0
    for(const p of pockets) {
      const dx=x-p.x,dz=z-p.z
      if(Math.abs(dx)>p.r*1.65||Math.abs(dz)>p.r*1.65)continue
      const u=(dx*p.c+dz*p.s)/p.r,v=(-dx*p.s+dz*p.c)/(p.r*p.aspect)
      const r=Math.hypot(u,v)
      if(r>1.48)continue
      const a=Math.atan2(v,u)
      // Low angular harmonics round off the circle unevenly. The changing
      // phase down the wall traces the spiral left by swirling gravel.
      const wave=(.024*Math.sin(3*a+p.phase)+.018*Math.sin(5*a-p.phase))*ramp(.15,.55,r)
      const swirl=Math.sin(3*a+p.phase+p.spin*18*r)*ramp(.45,.75,r)*(1-ramp(1.04,1.28,r))
      const rho=r/(1+wave)+(.008+.025*erosion)*swirl
      const hollow=1-ramp(.39+.128*erosion,.86+.345*erosion,rho)
      if(hollow>cut) {
        cut=hollow
        const floor=p.floor+.612*(1-erosion)**2+.076*Math.min(1,rho*rho)
        y=lerp(crown,floor,hollow)
      }
      const rim=Math.exp(-(((rho-1.045)/.19)**2))*p.lip*(.55+.45*Math.cos(a-p.phase))
      lip=Math.max(lip,rim)
      wet=Math.max(wet,1-ramp(.76,1.10,rho))
      spiral=Math.max(spiral,Math.abs(swirl)*hollow)
    }
    // Broad rounded lips stand only slightly proud of the surrounding bed.
    // The eroded margin slopes down toward the exposed, plucked edge.
    y+=.037*lip
    const edge=ramp(.57+.17*broad,1,m)
    const drop=ramp(-.33,.63,broad+.49*grain-.16*z)
    y*=1-edge*(.29+.39*drop+.057*erosion+.027*grain)
    const shade=(1-.32*wet)*(1-.18*spiral*erosion)*(1+.19*broad+.144*grain-.41*joint*(1-wet))
    const bleach=(1-wet)*ramp(.04,.40,broad)*.14
    return {y,color:[shade*(.97+bleach),shade*(1+bleach),shade*(1.025+bleach*.72)]}
  }

  return bench(options,28,20,(u,v)=>{
    const [x,z]=footprint(u,v),s=surface(x,z,Math.max(Math.abs(u),Math.abs(v)))
    return [x*W/10,s.y,z*D/7,s.color]
  },(x,y,z,t)=>{
    const bed=y/H+.28*x/W-.231*z/D
    const seam=(.5+.5*Math.cos(bed*23+phase))**9*Math.sin(Math.PI*t)
    const scale=1+.016*Math.sin(Math.PI*t)-.035*seam-.045*t*t
    const shade=lerp(.96,.72,t)*(1-.22*seam)
    return [scale,[shade*.97,shade,shade*1.025]]
  })
}
