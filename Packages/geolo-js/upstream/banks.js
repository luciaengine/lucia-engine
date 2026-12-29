import {stream} from './geology.js'
import {smax,smin,clamp,createRockNoise} from './landscaping-field.js'

// Horizontal coordinates are strike and cross-strike. The lithological
// boundaries are not an evenly spaced wave. A thin friable parting can
// retreat behind the weather-resistant bed above it.
const contacts=[-1.42,.09,.63,.88,1.66,1.87,2.38,3.21,3.38,4.02,4.38,5.08]
const front=[1.35,1.33,1.16,1.41,.94,1.24,1.38,1.14,1.21,1.1,.69]
const strength=[.38,.68,.13,.9,.09,.66,.97,.18,.84,.69,.5]
const ramp=(a,b,x)=>{const t=clamp((x-a)/(b-a),0,1);return t*t*(3-2*t)}
function jointPlanes(joint) {
  return [-6.28,-5.24,-3.93,-3.12,-1.47,-.15,.88,2.41,3.44,4.06,5.59,6.34].map((x,i)=>({
    x:x+(joint()-.5)*.48,lean:(joint()-.48)*.24,
    aperture:(i===4||i===6||i===9?.072:.009)+joint()*.04,
    end:joint()*2-.23,length:.43+joint()*.89
  }))
}
const acrossStrike=(x,z,noise)=>x+.32*z+noise.fbm2(x*.55,z*.6,2)*.19
const warp=(x,y,z,noise)=>noise.fbm3(x*.74+1,y*.81,z*.84,2)

// Thin beds form a continuous scour surface. A resistant wedge carries
// oblique, millimetre-scale laminae terminating at the next unconformity.
// Most cracks in this member are bedding-parallel, unlike the nearby tor.
function shelfFace(x,y,z,h,c,w,chip,side,back,base,noise) {
  const u=x+.46*z
  const level=h-.114*Math.sin(.82*u+.65)-.032*w
  const cross=h+.126*Math.sin(.71*u+1.91*h)-.057*x+.018*chip
  const lobe=.212*Math.cos(x*.94+.38)+.126*Math.sin(x*1.73+.43)
  const lean=.225*(1-ramp(.06,.68,h))-.118*ramp(1.02,1.81,h)
  const taper=.32*ramp(2.49,3.54,Math.abs(x-.42*h))
  const angular=.12*Math.abs(.51*u+.63*h-.03)-.21
  const wash=.164*ramp(.22,.71,x+.3*chip)*ramp(1.42,.48,level)
  const run=noise.fbm3(u*1.21,h*13.4,z*2.35,2)
  const shell=z-.971-.46*c.face+.086*w-.42*lobe+lean+taper+angular-.049*run+.048*chip
  const groove=(v,t,r)=>1-ramp(.0,r,Math.abs(v-t))
  const creases=.145*groove(level,.365,.079)+.182*groove(level,.946,.096)
    +.106*groove(cross,.651,.058)+.09*groove(cross,.785,.065)
    +.134*groove(level,1.284,.081)+.073*groove(cross,1.478,.073)
  const lens=.177*groove(level,.495,.16)*ramp(-1.11,1.53,x)
  const shelf=.18*ramp(.57,.654,cross)*ramp(1.31,1.04,cross)*ramp(2.41,.84,x)
  const scour=ramp(.21,.6,h)*ramp(1.03,.86,h)*(.19+.12*Math.sin(1.17*x))
  const slot=Math.min(.058-Math.abs(x-1.79+.56*z+.16*h+.074*w),z-.59,h-1.03)
  let d=smax(shell+creases-lens-shelf+scour+wash,slot,.025)
  const left=.73*ramp(.59,1.76,h)*ramp(.42,2.52,-x)
  const chamfer=.35*ramp(2.51,3.4,Math.abs(x))+.04*chip
  const crown=y-c.crown+.119*w+.045*chip+.109*groove(level,1.64,.089)
  d=smax(d,crown,.054)
  return smax(d,Math.max(side+left+chamfer+.076*run,back+.071*w,base),.08)
}

// A through-going master joint flares at the crown. Cross joints arrest
// against a thicker bed below. Offset the two lips independently so the
// shaded return is a real sloping wall behind the sunlit fracture plane.
function pillarFace(x,y,z,h,c,w,chip,side,back,base,shift) {
  const u=x+.195*z+.076*w+.072*(h-2.1)+.09*shift
  const master=u+.346+.069*Math.sin(h*2.29)
  const buttress=ramp(1.76,.14,h),top=ramp(3.41,4.52,h)
  const tip=.52+.19*w+.064*shift
  const slit=.028+.106*ramp(1.41,3.8,h)+.045*ramp(.1,.63,z)
  const crack=Math.min(slit-Math.abs(master),z+.025+.244*top,h-tip)
  const toe=Math.abs(master+.39)-.365
  const plane=u>0?.094*u:-.165*u
  const ledge=1-ramp(.017,.19,Math.abs(h-1.835+.057*w))
  const ledge2=1-ramp(.016,.117,Math.abs(h-3.183-.061*w+.037*x))
  const split=1-ramp(.006,.074,Math.abs(h-2.272+.053*w-.073*u))
  const lip=1-ramp(.063,.43,Math.abs(h-2.61+.083*chip))
  const rear=ramp(.12,-.16,master)
  const face=1.092+.269*buttress+.11*lip-.226*rear-.143*top+.18*c.face
  const shoulder=Math.max(.0,Math.abs(x+.082*z)-.94)*.67
  const crushed=.158*ramp(.0,.32,Math.abs(master))-.158
  let d=z-face+plane+shoulder-crushed+.105*w+.067*chip+(.08+.21*rear)*ledge+
    .181*ledge2+.082*split-.115*buttress+.074*(.84-h)*rear+.087*Math.sin(5.18*h+.6*u)
  const flank=side+.087*w+.09*chip+.172*ramp(.7,1.86,h)+
    .133*ledge+.146*ledge2+.095*u-.172*buttress+.23*top+.068*Math.sin(4.63*y+.65*z)
  d=smax(d,Math.max(flank,back+.066*w,base),.097)
  const crown=y-c.crown+.092*w+.065*chip+Math.max(0,.15-toe)*.13
  d=smax(d,crown,.079)
  d=smax(d,crack,.028)
  const line=x-.537-.163*z+.149*h-.046*w
  const split2=Math.min(.048-Math.abs(line),z-.46,3.171-h,h-2.55+.079*w)
  const split3=Math.min(.079-Math.abs(u-.861+.231*h-.11*w),z-.11,1.86-h,h-.31+.18*chip)
  const broken=Math.min(.075-Math.abs(h-1.867+.086*chip+.106*u),z-.74-.29*u,x+.04,1.49-x)
  const notch=Math.min(.058-Math.abs(h-3.16+.038*w+.049*u),z-.56,u+.51)
  const spall=Math.min(.138-Math.abs(master+.039-.41*h-.186*w),z-.4,1.358-h+.18*w,h-.39)
  return smax(d,Math.max(split2,split3,broken,notch,spall),.026)
}

// Keep a signed coordinate through the plane even when the opening is
// narrower than a triangle. Alternating signs across successive joints
// avoid a spurious zero halfway between neighbouring planes.
export function jointTraces(p,seed) {
  const planes=jointPlanes(stream(seed,'joint','spacing'))
  const noise=createRockNoise(seed*977+13)
  const out=new Float32Array(p.length/3*2)
  for(let i=0,k=0;i<p.length;i+=3,k+=2) {
    const x=p[i],y=p[i+1],z=p[i+2]
    const w=warp(x,y,z,noise),u=acrossStrike(x,z,noise)+.11*w
    let best=Infinity,index=0
    for(let n=0;n<planes.length;n++) {
      const d=u-planes[n].x-planes[n].lean*(y-1.5)
      if(Math.abs(d)<Math.abs(best)){best=d;index=n}
    }
    const f=planes[index],tip=y-f.end-.22*w
    const extent=1-((tip-.77)/(1.46+f.length))**2-((z-.42)/(1.3+f.length))**2
    out[k]=index%2?-best:best
    out[k+1]=ramp(-.09,.29,extent)*(.42+f.aperture*4.8)
  }
  return out
}

export function makeBanks(rock,seed,noise,cut,form='wall') {
  const karst=rock==='limestone'
  const shelf=form==='shelf',pillar=form==='pillar'
  const extent=shelf?3.18:pillar?1.31:6.035,rear=shelf?.65:pillar?.81:2.03
  const rnd=stream(seed,'mass','benches'),joint=stream(seed,'joint','spacing')
  const contour=stream(seed,'mass','silhouette')
  const flank=(contour()-.5)*.81,collapse=(contour()-.47)*1.69,shift=(contour()-.5)*1.61
  // Piecewise-linear crown envelopes store actual profile breaks. Blunt
  // remnant towers and fallen shoulders interrupt the bedding.
  const profile=karst?
    [[-6.45,.76],[-5.65,1.25],[-5.1,2.62],[-3.97,2.74],[-3.48,1.68],[-2.25,2.46],[-1.88,3.74],[-.65,4.05],[.54,3.55],[1.13,2.35],[1.57,3.35],[3.17,3.58],[3.65,2.02],[4.8,2.12],[5.8,1.08],[6.55,.53]]:
    [[-6.45,.83],[-5.36,1.42],[-4.86,2.28],[-4.16,2.63],[-3.64,3.35],[-2.2,3.71],[-1.62,3.66],[-.48,3.33],[.22,2.11],[1.2,2.19],[1.58,3.67],[2.65,3.79],[3.82,3.34],[4.36,2.37],[5.57,1.48],[6.48,.68]]
  for(const p of profile){ p[0]+=(rnd()-.5)*.36;p[1]+=(rnd()-.5)*.36 }
  const fractures=jointPlanes(joint)
  const facets=stream(seed,'mass','face-dip')
  const columns=fractures.map(()=>({strike:(facets()-.5)*.44,tilt:(facets()-.31)*.251}))
  const layers=front.map((depth,i)=>{
    const pieces=fractures.map(()=>{
      // Fractures propagate through several beds. The exposed face recedes
      // by the depth of a missing fragment only where that fragment fell.
      const lost=joint()<(i>1?.20:.06)
      return {offset:(joint()-.5)*.29-(lost?.25+joint()*.29:0),slope:(joint()-.5)*.48,dip:(facets()-.46)*.51,
        chip:.027+joint()*.128,shale:joint()<.54,cut:joint()*1.27+.11}
    })
    return {lo:contacts[i],hi:contacts[i+1],depth,hard:strength[i],pieces}
  })
  const crossCuts=[-1.31,-.42,.52,1.57].map(z=>z+(joint()-.5)*.33)
  const recess=stream(seed,'bed','alcove')
  const hollow=[-1.5+(recess()-.5)*.75,1.29+recess()*.24,1.4+recess()*.74,.36+recess()*.22]
  return {
    column(x,z) {
      const across=acrossStrike(x,z,noise)
      let k=1
      while(k<profile.length-1&&profile[k][0]<across)k++
      const [x0,h0]=profile[k-1],[x1,h1]=profile[k]
      let crown=h0+(h1-h0)*clamp((across-x0)/(x1-x0),0,1)
      const talweg=noise.fbm2(x*.68+1.6,z*.91,3)
      if(shelf) {
        crown=1.72+flank*.35+.063*x-.12*z+.123*talweg+.117*Math.cos(1.42*x+shift)-
          .39*ramp(2.43,3.56,Math.abs(across))+.18*ramp(.36,.19,Math.abs(x-.96))
      }else if(pillar) {
        crown=4.27+.29*flank+.104*x-.094*z+.21*talweg-.41*ramp(.69,1.54,Math.abs(across))-
          .93*ramp(.89,1.43,-across)
      }else {
        crown+=talweg*.39-.118*z+flank*Math.sin(.69*x+shift)+collapse*Math.exp(-.59*(across-shift)**2)
        if(!karst)crown+=.35*ramp(1.14,2.14,across)*ramp(3.88,2.16,across)-.21*ramp(-.3,-1.7,across)
      }
      const cross=z-.32*x+.14*talweg
      let jointGap=4
      for(const plane of crossCuts)jointGap=Math.min(jointGap,Math.abs(cross-plane))
      const face=(.26*Math.sin(1.34*x+.88)+.25*talweg+.2*Math.cos(.53*x-1.3))*(shelf?.57:pillar?.45:1)
      const footprint=Math.max(Math.abs(x+.12*z)-extent,z-1.24-face,-rear-.13-z)
      const channels=karst?noise.worley2(x*.89+1.2,z*1.1):null
      const base=-.085*x+.04*z+.035*Math.sin(.82*x+.63*z)+.011*Math.sin(2.4*x-.71*z)
      const fold=.014*Math.sin(2.2*x+z*1.41)
      return {crown,footprint,across,face,jointGap,talweg,channels,base,fold}
    },
    sample(x,y,z,c) {
      const base=-.55-y
      if(base>.24||y>c.crown+.74||c.footprint>1.3)return cut?Math.max(base,y-c.crown,c.footprint,-z):Math.max(base,y-c.crown,c.footprint)
      const h=y+c.base+.022*Math.sin((y+c.base)*3.1+x*.79+z*.66)+c.fold
      // The inner return has no exposed boundaries in this region.
      if(!shelf&&!pillar&&!karst&&z<-.91&&z> -1.65&&Math.abs(x)<5.36&&y>-.28&&y<c.crown-1.11)
        return cut?-z:-.27
      const w=warp(x,y,z,noise)
      const u=c.across+.11*w
      let k=0
      while(k<fractures.length-2&&fractures[k+1].x+fractures[k+1].lean*(y-1.5)<u)k++
      const left=fractures[k],right=fractures[k+1]
      const a=u-left.x-left.lean*(y-1.5),b=right.x+right.lean*(y-1.5)-u
      const seam=Math.min(a,b),f=a<b?left:right
      const center=(b-a)*.5
      const active=ramp(f.end-.2,f.end+.36,y)
      const crack=1-ramp(0,f.aperture+.09,Math.abs(seam))
      const back=-rear-z+c.talweg*.115
      const side=Math.abs(x+.085*z+.044*w)-extent
      if(shelf||pillar) {
        const chip=noise.fbm3(x*3.47,y*4.18,z*3.64,2)
        const d=shelf?shelfFace(x,y,z,h,c,w,chip,side,back,base,noise):
          pillarFace(x,y,z,h,c,w,chip,side,back,base,shift)
        return cut?Math.max(d,-z):d
      }
      const basement=Math.max(side,back,z+.57,y-c.crown+.22)
      let d=basement
      let n=0
      while(n<layers.length-1&&h>layers[n].hi)n++
      const fractureRough=noise.fbm3(x*3.32,y*3.87,z*3.16,2)
      const micro=.109*fractureRough+.14*w
      const cutTop=c.crown-y
      const taper=ramp(extent*.75,extent,Math.abs(x))
      const hardEdge=.051
      if(karst) {
        const {f1,f2}=c.channels
        const sink=1-ramp(.025,.25,f2-f1)
        const depth=1.28+c.face*.75+.23*w-.27*taper
        const clint=ramp(.1,2.4,y)
        const slot=1-ramp(.012,.148+clint*.082,Math.abs(seam))
        const solution=(1-ramp(.02,.21,c.jointGap))*(.19+clint*.36)
        const band=h+.036*w+.021*Math.sin(1.7*c.across)
        const sheet=layers[n]
        const bedding=Math.min(Math.abs(band-sheet.lo),Math.abs(sheet.hi-band))
        const bench=(1-ramp(.013,.146,bedding))*(.21+.18*w)
        const ledge=(sheet.hard-.61)*.36
        const pores=Math.abs(z-depth)<.94?noise.worley3(x*1.42,y*1.86,z*1.56):null
        const pit=pores ? .33*(1-ramp(.06,.32,pores.f1)):0
        // Rain solution enlarges joints from above, then drains in thin,
        // discontinuous flutes down tilted, joint-bounded faces.
        const groove=1-ramp(.012,.148,Math.abs(Math.sin(7.23*u+.72*w)))
        const flutes=groove*ramp(.13,.89,clint+.41*w)*.167
        const tilt=columns[k].tilt
        const flank=z-depth+center*.28+bench+pit+micro+slot*(.31+.59*clint)
          -ledge+flutes-tilt*(y-.66)+.069*noise.fbm3(x*2.7,y*8,z*3,2)
        const crown=-cutTop+.074*fractureRough+.48*sink+solution+.74*slot+.1*w
        d=smax(flank,crown,.073)
        d=smax(d,Math.max(side+.049*w,back,base),.075)
        return cut?Math.max(d,-z):d
      }
      // Differential erosion leaves lateral shelves and an inclined face
      // below a resistant overhang. Fine bedding rakes across several joints.
      const dip=columns[k]
      const flute=z>-.28?noise.fbm3(x*1.73,h*11.1+.71*w,z*2.08,2):0
      const returnDepth=Math.max(0,1-((x-hollow[0])/hollow[2])**2-((h-hollow[1]-.06*w)/hollow[3])**2)
      const scoop=.61*returnDepth*(1+.22*fractureRough)
      const rake=.042*Math.sin(h*18.6+.79*x+w*1.78)+.06*flute
      const shear=.06*Math.sin(.84*x+2.32*h)+.061*fractureRough
      const softLamina=.072*(1-ramp(.0,.062,Math.abs(h-2.74-shear)))+
        .091*(1-ramp(.0,.064,Math.abs(h-1.067-.17*Math.cos(.82*x)+shear*.54)))
      const upper=1-ramp(.06,.64,Math.abs(h-2.77))
      const retreat=scoop+softLamina+rake*(.31+upper*.71)+.038*flute
      // One local cross-set truncates the upper bank. Shallow scoops
      // follow the softer grains immediately below.
      const rakeBed=h-.15*Math.sin(.85*x+.59*z)+.112*x+.033*w
      const reach=ramp(-5.4,-3.69,x)*ramp(.42,-1.45,x)
      const fluteLip=reach*((1-ramp(.021,.127,Math.abs(rakeBed-1.984)))*.21
        -(1-ramp(.057,.295,Math.abs(rakeBed-2.182)))*.12)
      const arch=1-ramp(.01,.28,Math.abs(h-1.47-.108*Math.cos(1.78*x+.31)+.052*fractureRough))
      const pocks=arch*ramp(.08,.75,x)*ramp(4.9,3.22,x)*ramp(-.42,.19,fractureRough+.57*w)
      for(let j=Math.max(0,n-1);j<=Math.min(layers.length-1,n+1);j++) {
        const layer=layers[j],p=layer.pieces[k]
        const t=h-layer.lo,s=layer.hi-h
        const lip=Math.min(s,t)
        const dissolve=(1-layer.hard)*.13
        const offset=p.offset+(p.slope+dip.strike)*center+(h-1.67)*dip.tilt
        const face=layer.depth+c.face+offset+.095*w-.29*taper+(t-s)*p.dip*.38
        const edge=Math.max(.0,p.chip-lip)*.42
        const undercut=p.shale?(1-ramp(.0,.22,t))*.08:0
        const chip=Math.max(0,p.chip*1.38-seam)*(.56+.54*layer.hard)
        let wall=z-face+edge+chip+undercut+micro+retreat+fluteLip+.24*pocks
        wall+=dissolve*(.5+.5*w)
        wall+=Math.max(0,.15-Math.abs(t-p.cut-.18*w))*.6
        const jointWidth=f.aperture*(.95+.34*ramp(.5,3.11,h))
        const fissure=Math.min(jointWidth-Math.abs(seam),Math.max(z-face+f.length,y-c.crown+.69),y-f.end-.22*w)
        wall=smax(wall,fissure,.035)
        // The beds overlap in their core. Partings open only at the rim.
        const split=ramp(-.34,-.035,wall)
        const bedding=-lip-.095+split*(.085+.031*(1-layer.hard))+.033*fractureRough
        const body=smax(wall,bedding,hardEdge*(1.16-layer.hard*.47))
        d=smin(d,body,.034)
      }
      let roof=-cutTop+.13*w+.089*fractureRough
      const cap=layers[n]
      roof+=.1*(1-cap.hard)*ramp(0,.15,h-cap.lo)
      roof+=active*crack*.31+(1-ramp(.012,.19,c.jointGap))*.11
      const transverse=Math.min(.048-c.jointGap+.012*w,y-c.crown+.76+.14*fractureRough)
      d=smax(d,transverse,.019)
      d=smax(d,roof,.085)
      d=smax(d,Math.max(side+.049*w,back,base),.075)
      return cut?Math.max(d,-z):d
    }
  }
}
