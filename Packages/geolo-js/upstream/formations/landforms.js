import {stream} from '../geology.js'
import {createVolumeNoise} from '../landscaping-field.js'
import {Shell,clamp,lerp,ramp} from './shell.js'
import {beds} from './beds.js'
import {pavement} from './pavement.js'
import {talus} from './talus.js'
import {potholes} from './potholes.js'
import {rocheMoutonnee} from './roche-moutonnee.js'

// A polar section cut through a rounded rectangle. The angles stay in
// order even where a fracture runs deep into the side of a buttress.
function outline(a,n) {
  const x=Math.cos(a),z=Math.sin(a)
  const r=(Math.abs(x)**n+Math.abs(z)**n)**(-1/n)
  return [x*r,z*r]
}

function course(mesh,count,levels,point) {
  mesh.body(()=>{
    const rings=levels.map(([t,r])=>Array.from({length:count},(_,j)=>point(t,r,Math.PI*2*j/count)))
    mesh.loft(rings)
    mesh.fan(rings[0],point(0,0,0),false)
    mesh.fan(rings.at(-1),point(1,0,0),true)
  })
}

function tor({size:[width,height,depth],seed,id,level,erosion,root}) {
  const mesh=new Shell(),plan=stream(seed,id,'tor/joints')
  const {fbm3}=createVolumeNoise(plan()*4294967296)
  // Wide, intersecting seats survive the rounding of the corners. The
  // block boundaries, tilt and contact planes are shared by all tiers.
  const dip=(plan()-.28)*.16
  const blocks=[
    [-.105,-.054,.565,.755,0,.349],[-.148,-.099,.451,.67,.308,.693],
    [.067,-.115,.22,.52,.288,.615],[-.191,-.053,.454,.568,.645,.836],
    [-.162,-.032,.408,.615,.79,.987],
    [.283,-.044,.349,.648,0,.25],[.286,-.094,.307,.616,.204,.529],
    [.26,-.175,.305,.485,.482,.655],
    [-.399,-.122,.193,.487,0,.374],[-.38,-.16,.183,.469,.32,.517],
    [-.224,.331,.337,.357,0,.171],[.018,.293,.255,.37,0,.259],
    [.293,.251,.31,.294,0,.095],[-.394,.166,.188,.31,0,.133]
  ]
  const levels=[
    [0,.49],[.022,.67],[.069,.805],[.131,.898],[.212,.953],[.351,.995],[.49,1],
    [.69,.98],[.784,.94],[.886,.872],[.961,.743],[.988,.602],[1,.414]
  ]
  const rings=levels.filter((_,k)=>level===0||!(k%2)||level===1&&k%3===0)
  for(const [i,[cx,cz,w,d,lo,hi]] of blocks.entries()){
    const r=stream(seed,id,'tor/block/'+i)
    const a=(r()-.5)*.71,c=Math.cos(a),s=Math.sin(a),bias=(r()-.5)*.38
    const px=cx+(r()-.5)*.056,pz=cz+(r()-.5)*.104
    const n=lerp(7.5,2.1,erosion)+1.85*r(),notch=r()*1.7-.85,flank=r()>.5?1:-1
    const tint=.77+.31*r(),tilt=(r()-.5)*.213
    const roll=r()-.5,joint=r()-.5,skew=(r()-.5)*.51
    const facet=[.67+.26*r(),.66+.36*r(),.73+.33*r(),.78+.21*r()]
    const bottom=lo===0?-root:lo*height
    course(mesh,[48,24,12][level],rings,(t,radius,angle)=>{
      const [u,v]=outline(angle,n)
      const x=u*w,z=v*d
      const mass=fbm3(4*x,1.98*t+i*3.1,3.8*z,3)
      const chips=fbm3(11*x+i,3*t,8*z,2)
      const crack=ramp(.24,.02,Math.abs(u-notch+bias*t+.085*mass))*ramp(.3,.96,v*flank)
      const rounding=1-(1-radius)*(.32+.68*erosion)
      const plane=facet[(u>0?1:0)+(v>0?2:0)]/Math.max(.5,Math.abs(u*(.69+skew))+Math.abs(v*(.68-skew)))
      const shoulder=Math.max(0,(t-.44)*(.25+.81*joint)*u)
      const seam=ramp(.15,.024,Math.abs(t-.43+joint*u*.26+.08*v+.07*mass))
      const R=radius?rounding*Math.min(1,plane)*(1.02+.18*mass+.064*chips+.078*v*u
        -.21*crack-.18*shoulder-.071*seam-.25*roll*t*v):0
      const X=px+.5*R*(x*c-z*s)+w*bias*(t-.5),Z=pz+.5*R*(x*s+z*c)
      const y=lerp(bottom,hi*height,t)+(hi-lo)*height*R*(tilt*u+.12*mass-.074*crack+.18*roll*v)
      const shade=tint*clamp(.65+.4*ramp(.04,.31,t)+.19*mass+.15*chips-.3*crack-.24*seam,.32,1.34)
      const patina=ramp(.14,.57,fbm3(X*6,t*.88,Z*8,3))*(.66+.33*erosion)
      // The centre of the broad upper seat is an exact LOD landmark.
      const ceiling=(hi+dip*(px+w*bias*.5)-.021*R*R)*height
      return mesh.vertex([X*width,Math.min(y+height*dip*X,ceiling),Z*depth],
        [shade*(.93-.29*patina),shade*(1+.064*patina),shade*(1.076-.34*patina)])
    })
  }
  return mesh
}

// A broad tableland retreats along nearly vertical joints. On the coast
// the same construction takes a steep dip and loses its foot to the sea.
function remnant({size:[width,height,depth],seed,id,level,form,erosion,root}) {
  const mesa=form==='mesa',mesh=new Shell()
  const plan=stream(seed,id,form+'/profile'),split=stream(seed,id,form+'/joint')
  const {fbm3,fbm2}=createVolumeNoise(plan()*4294967296)
  const dip=mesa?-.022+plan()*.037:.05+plan()*.041
  const retreat=mesa?erosion*.195:erosion*.131
  const phase=plan()*6.28,lean=mesa?-.09-plan()*.047:-.059-plan()*.064
  const blocks=mesa?[[0,0,1,1,1,0]]:[
    [-.043,-.063,.485,.692,1,.072],[.232,-.109,.259,.486,.675,-.14],
    [-.321,-.162,.223,.48,.451,.19],[-.35,.181,.268,.406,.189,-.24],
    [.308,.179,.249,.373,.163,.41],[.457,-.086,.16,.27,.12,-.25],
    [.13,.313,.144,.23,.105,.38],[-.167,.333,.139,.217,.092,-.44]
  ]
  const joints=Array.from({length:mesa?23:12},(_,i)=>{
    const a=6.283185*(i+.64*split())/(mesa?23:12)
    return [Math.cos(a),Math.sin(a),.04+.117*split(),.08+split()*.21,(split()-.5)*.4,split()]
  })
  for(const [m,[cx,cz,w,d,h,yaw]] of blocks.entries()){
    // The thin hard lip, the wave notch and the toes of the scree are
    // retained as stations even on the coarsest mesh.
    const ledges=mesa?[
      [0,1.05],[.031,1.02],[.069,.966],[.112,.946],[.134,.921],[.156,.874],[.224,.767],
      [.33,.667],[.415,.627],[.48,.599],[.505,.584],[.559,.598],[.611,.585],
      [.678,.587],[.729,.598],[.746,.618],[.82,.612],[.858,.605],[.926,.608],
      [.965,.63],[.991,.62],[1,.598]
    ]:[
      [0,1],[.053,1],[.091,.946],[.126,.817],[.149,.769],[.188,.788],[.223,.892],
      [.284,.872],[.347,.822],[.49,.808],[.53,.738],[.567,.774],[.678,.736],
      [.709,.704],[.82,.681],[.86,.603],[.92,.58],[.972,.557],[1,.499]
    ]
    const outlinePower=mesa?3.9+plan()*1.9:3+plan()*1.9
    const c=Math.cos(yaw),s=Math.sin(yaw)
    const steps=level===0?3:level===1?2:1,levels=[]
    for(let i=0;i<ledges.length-1;i++){
      const [t,r]=ledges[i],[b,q]=ledges[i+1]
      const n=b-t<.04||m>2?1:steps
      for(let j=0;j<n;j++)levels.push([lerp(t,b,j/n),lerp(r,q,j/n)])
    }
    const last=ledges.at(-1)[1]
    levels.push([1,last],[1,last*.83],[1,last*.52],[1,last*.24])
    const count=mesa?[160,96,64][level]:[68,44,28][level]*(m===0?1:m<3?.75:.5)
    course(mesh,count,levels,(t,radius,a)=>{
      const [u,v]=outline(a,outlinePower),U=Math.cos(a),V=Math.sin(a)
      const cap=t===1?radius/last:1
      const X=u*radius,Z=v*radius
      const bulk=fbm3(U*2.35,t*1.26+m*2.91,V*2.35,3)
      const chips=fbm3(9*U+phase,5*t,9*V+m,3)
      const flutes=fbm2(U*13+1.6*t,V*13+phase,2)
      let fracture=0
      for(const [x,z,b,d,slant,end] of joints){
        if(U*x+V*z<.76)continue
        const dist=Math.abs(U*z-V*x+slant*(t-.68)+.021*chips)
        fracture=Math.max(fracture,d*ramp(b,0,dist)*ramp(end*.59-.14,end*.59+.17,t))
      }
      const notch=mesa?0:ramp(.22,0,Math.abs(t-.112)*2)
      const strata=mesa?ramp(.15,.55,t):.6
      const scarp=ramp(-.36,.36,U+.12*V)
      const talus=1-ramp(.28,.65,t)
      const fall=mesa?.226*ramp(.04,.31,X+.029*Z)*ramp(.42,.72,t):0
      const rock=1+.205*bulk+.059*chips+.083*flutes-(.61+erosion*.7)*fracture
      const radiusScale=clamp(rock-retreat*(mesa?strata:1.75*notch)+talus*scarp*.1,.43,1.24)
      const x=radiusScale*X*w*.5,z=radiusScale*Z*d*.5
      const worldX=cx+c*x-s*z+lean*h*t,worldZ=cz+s*x+c*z
      // Shape the skyline once per vertical joint. Lifting a single high
      // frequency sample here would produce a thin ridge at the summit.
      const crest=fbm2(1.74*U+phase,1.58*V+m,2)
      const breakage=(mesa?.018:.059)*crest-(mesa?.036:.085)*fracture
      const tilt=Math.min(-.007,breakage+dip*(mesa?U:V)-(mesa?.022:.092))
      const y=t===0?-root:height*h*t*(1+tilt*cap**1.58-fall)
      const sand=mesa?ramp(.56,.16,t):0
      const shade=clamp(.932+.25*bulk+.14*chips+.186*flutes-.81*fracture*cap-.23*notch,.29,1.43)
      const salt=mesa?ramp(.925,.975,t):ramp(.81,.99,t)*ramp(-.42,.34,bulk)
      const color=mesa?
        [.984+.33*sand+.28*salt,.698+.43*sand+.28*salt,.516+.31*sand+.38*salt]:
        [.98+.7*salt,1+.69*salt,.95+.55*salt]
      return mesh.vertex([worldX*width,y,worldZ*depth],color.map(v=>v*shade))
    })
  }
  return mesh
}

export function landform(options) {
  switch(options.form) {
    case 'tafoni':case 'fold':return beds(options)
    case 'graniteTor':return tor(options)
    case 'talus':return talus(options)
    case 'pavement':return pavement(options)
    case 'rocheMoutonnee':return rocheMoutonnee(options)
    case 'potholes':return potholes(options)
    case 'mesa':case 'seaStack':return remnant(options)
  }
}
