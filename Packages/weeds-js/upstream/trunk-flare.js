import {Vector3} from 'three'
import {clamp01 as clamp,ease,stream,tau} from './branching.js'
import {planCollar} from './root-collar.js'

// Species placement is an artistic assumption. These coefficients control
// the reach at grade, the upper swell, ridge strength and ridge sharpness.
// Beech has broad smooth folds, oak long ribs, birch a narrower foot.
const profiles={
  oak:   {reach:1.83,swell:.33,crest:1.33,sharp:.82},
  beech: {reach:1.89,swell:.29,crest:1.08,sharp:.68},
  linden:{reach:1.71,swell:.27,crest:1.18,sharp:.79},
  birch: {reach:1.62,swell:.17,crest:.81,sharp:.75}
}
const common={reach:1.26,swell:.16,crest:.7,sharp:.79}

export function stemBase(f,nodes,seed){
  const random=stream(seed+5081),R=f.height*f.girth
  let next=2
  while(nodes[next].p.y<5.08*R&&nodes[next].kids.length===1&&nodes[next].kids[0]===next+1)next++
  const end=nodes[next].p,top=Math.max(.4,Math.min(4.5,end.y/R-.53))
  const phase=f.buttresses[0].a,turn=phase+random.range(-.19,.19)
  const bend=phase+random.range(.77,5.51),bow=R*random.range(.105,.205)
  const model=profiles[f.profile]??common
  const knots=[],shoots=[]
  f.stem={R,next,top,model,turn,knots,tiltX:end.x*R/end.y,tiltZ:end.z*R/end.y,
    bowX:bow*Math.cos(bend),bowZ:bow*Math.sin(bend),
    vigour:Math.min(1,.58+f.age/88)*random.range(.94,1.06),
    oval:random.range(.24,.56),twist:random.range(-.11,.11),phase:random.range(-1,1)}
  supportGaps(f)
  if(f.skin==='furrows'&&f.age>24){
    // Basal shoots use a strong support. Put a closed socket above
    // a weaker one, where the parent branch has been shed.
    const lime=f.profile==='linden'
    const a=f.buttresses[lime?0:1].a+random.range(-.38,.38)
    const h=lime?random.range(1.42,2.1):random.range(2.07,3.38)
    const width=lime?.31:.24
    knots.push({a,h,width,rise:lime?.21:.12})
    if(lime){
      for(const side of [-1,1])knots.push({a:a+side*.27,h:h+random.range(-.3,.24),width:.16,rise:.13})
      knots.push({a:a+2.6,h:2.86,width:.23,rise:.14})
      if(!f.lift)for(const side of [-1,1]){
        const theta=a+side*.17,y=h+.06*side
        const part=section(f,y,128)
        const p=pointAt(f,part,theta)
        p.x-=.13*R*Math.cos(theta);p.z-=.13*R*Math.sin(theta)
        const out=theta+side*.48
        const d=new Vector3(Math.cos(out),random.range(1.45,2.92),Math.sin(out))
        // Continue the stalk back into the wood. The coarser rings
        // can pass inside the raised skin of the burr.
        p.addScaledVector(d,-.135*R)
        shoots.push({p,d})
      }
    }
  }
  // Plan against a fixed shoulder so the placement is independent of LOD.
  if(model!==common&&model!==profiles.oak){
    const row=section(f,.475,288)
    planCollar(f,seed,Array.from(row.values,(_,i)=>sample(f,row,(288-i)%288).p))
    return shoots
  }
  planSkirt(f)
  return shoots
}

function supportGaps(f){
  // A wide bay between two supports leaves a vertical hollow instead
  // of a flat web from one ridge to the next.
  f.buttresses.forEach((rib,i,ribs)=>{
    const neighbour=ribs[(i+1)%ribs.length]
    rib.gap=neighbour.a+(i===ribs.length-1?tau:0)-rib.a
    rib.hollow=.27*ease((rib.gap-1.61)/.61)
  })
}

// Secondary thickening follows the loaded stem. Leave the original root
// guides alone, including every explicit anchor supplied by the host.
export function oakBole(f,seed){
  const r=stream(seed+4139),cork=clamp((f.age-9)/63)
  const stem={...f.stem,cork,knots:[]},buttresses=f.buttresses.map(rib=>({...rib}))
  const bole={...f,stem,buttresses}
  const {R,phase,top}=stem
  const count=f.rootOffsets?buttresses.length:5+Math.floor(r()*3)
  while(buttresses.length<count){
    const rib=buttresses.reduce((a,b)=>a.gap>b.gap?a:b)
    const a=rib.a+rib.gap*r.range(.42,.58)
    buttresses.splice(buttresses.indexOf(rib)+1,0,{
      a,shoulder:r.range(.72,1.08),length:R*r.range(3.2,4.2),offset:0,
      bend:r.range(-.36,.36),burial:r(),split:r.range(-.88,.88),spread:r.range(.28,.47)
    })
    supportGaps(bole)
  }
  stem.bowX*=1+.84*cork
  stem.bowZ*=1+.84*cork
  stem.twist+=Math.sign(stem.twist||phase)*.093*cork
  if(f.stem.knots.length&&top>2){
    // Occluded branches leave a high rolled lip. Buds just below an
    // old wound grow into a cluster of smaller, offset swellings.
    const bearing=f.stem.knots[0].a
    for(let i=0;i<3;i++){
      const a=bearing+2.16*i+r.range(-.36,.36)
      const h=top*([.57,.79,.4][i]+r.range(-.074,.074))
      const width=r.range(.24,.36)*Math.min(1,top/4)
      stem.knots.push({a,h,width,rise:r.range(.15,.26)*cork,socket:true})
      if(i===1)continue
      const side=r()<.5?1:-1
      for(let j=0;j<4;j++)stem.knots.push({
        a:a+side*width*r.range(.51,1.52),h:h-width*r.range(.45,1.64),
        width:r.range(.11,.21),rise:r.range(.05,.15)*cork
      })
    }
  }
  planSkirt(bole,f)
  return bole
}

// A continuous skirt carries the flared ribs all the way to grade.
// The soil must meet the buried wall beyond the exposed shoulder.
function planSkirt(f,rest){
  const {R,turn}=f.stem,phase=f.buttresses[0].a
  const ground=section(f,0,144)
  const dormant=rest&&section(rest,0,144)
  const shoulder=section(f,.21,72),n=shoulder.values.length
  const radii=Array.from(shoulder.values,(_,i)=>{
    const p=sample(f,shoulder,i).p
    return Math.hypot(p.x,p.z)
  })
  f.stem.mound=radii.map((r,j)=>{
    const a=turn-tau*j/n,p=sample(f,ground,2*j).p
    let mean=0
    for(let k=-4;k<=4;k++)mean+=radii[(j+n+k)%n]*(5-Math.abs(k))/25
    // Soil gathers in sheltered bays and rolls over the nose of a
    // crest. Vary that line along the flanks to break up long arcs.
    const roll=clamp(Math.max(1.17*(2.33-r/R),(r-mean)*3.1/R))
    const ripples=.022*Math.sin(5*a+phase)+.019*Math.cos(11*a)+.016*Math.sin(17*a+2*phase)
    const rise=R*(.185+.059*roll+ripples)
    const inner=.63*mean+.37*r+1.7*(.21*R-rise)-.074*R
    const run=Math.max(5.4*rise,R*(1.67+.29*Math.sin(3*a)+.21*Math.cos(8*a))+.32*mean)
    return {at:p.multiplyScalar(inner/Math.hypot(p.x,p.z)).toArray(),rise,run}
  })
  for(const rib of f.buttresses){
    let best=Infinity
    for(let j=3;j<=7;j++){
      const a=rib.a+rib.gap*j/10
      const p=pointAt(f,ground,a),r=Math.hypot(p.x,p.z)
      // The offline export is unloaded. Keep litter clear of both feet.
      const edge=dormant?Math.max(r,pointAt(rest,dormant,a).length()):r
      if(edge>=best)continue
      best=edge
      rib.pocket=p.multiplyScalar(dormant?(edge+.43*R)/r:1+.36*R/r).toArray()
    }
  }
}

// The last few centimetres of bark carry a damp tide line. Interpolate
// between adjacent contact samples so the weathering follows the bank.
export function bankHeight({mound},p){
  const n=mound.length,u=(1-Math.atan2(p.z,p.x)/tau)*n
  const i=Math.floor(u),t=u-i,a=mound[i%n],b=mound[(i+1)%n]
  const x=a.at[0]*(1-t)+b.at[0]*t,z=a.at[2]*(1-t)+b.at[2]*t
  const along=Math.hypot(p.x,p.z)-Math.hypot(x,z)
  const lift=(a.at[1]+a.rise)*(1-t)+(b.at[1]+b.rise)*t
  return lift*(1-ease(along/(a.run*(1-t)+b.run*t)))
}

function pointAt(f,row,a){
  const n=row.values.length
  return sample(f,row,(n+Math.round(-a*n/tau)%n)%n).p
}

// Turn nearly horizontal at the ground, matching value and tangent
// to the exponential taper above the foot.
function runout(t,scale){
  if(t>=.5)return Math.exp(-t/scale)
  const a=Math.exp(-.5/scale),u=2*t
  return a+.27*(1-Math.sqrt(u))+.25*(a/scale-.27)*(1-u*u)
}

// At the soil line broad ridges fan out and split. Higher up, carry
// that asymmetry into the bole with low angular harmonics. Normalise
// around an entire section so adding a rib does not inflate the stem.
function section(f,h,n){
  const {R,model,turn,top,bowX,bowZ,tiltX,tiltZ,vigour,oval,phase,twist}=f.stem
  const t=Math.max(0,h),q=clamp(t/top),curl=Math.sin(Math.PI*q)
  const x=tiltX*t+bowX*curl,z=tiltZ*t+bowZ*curl
  const lobes=.91*ease((t-1.09)/2.14),split=1-ease(t/.5)
  // Limit shoulder width so even three broad ribs leave distinct hollows.
  const ribs=f.buttresses,sharp=Math.max(3.08,model.sharp*ribs.length)**2*(1-.07*split)
  const values=new Float64Array(n),offsets=new Float64Array(n)
  const fans=split?new Float64Array(n):null
  const folds=1-ease(t/1.62),hollows=1-ease(t/1.88)
  const drift=.24*Math.exp(-t*1.73)-.09*t
  let sum=0,peak=-Infinity
  for(let i=0;i<n;i++){
    const a=-tau*i/n
    let ridge=0,slope=0,total=0
    for(const rib of ribs){
      const theta=a-rib.a-rib.bend*drift
      const muscle=Math.exp(-sharp*(1-Math.cos(theta))/(.42+.59*rib.shoulder))
      let fold=0
      if(folds){
        const side=rib.bend<0?-1:1,divide=.21+.88*(1-rib.burial)**1.4
        const s=Math.sin(theta)*ribs.length,bank=side*(.4+rib.bend*.62)
        const line=s+bank*(.55+.72*split)+.2*Math.sin(3*t+rib.length/R)
        const channels=Math.exp(-11*line*line)+.66*Math.exp(-16*(line-side*1.42)**2)
        fold=muscle*channels*(.055+.112*split*divide)*folds
        if(fans){
          const fork=theta-rib.split*(1.8+.95*split)/ribs.length
          const valley=theta+side*.96/ribs.length,reach=rib.length/R-3.32
          const daughter=(rib.spread+.21*reach)*Math.exp(-sharp*2.35*(1-Math.cos(fork)))
          const cleft=.133*Math.exp(-sharp*4.8*(1-Math.cos(valley)))
          fans[i]+=split*(divide*(daughter-cleft)+muscle*(.48*reach-.16))
        }
      }
      ridge+=rib.shoulder*(muscle-fold)
      if(rib.hollow&&hollows){
        const gutter=theta-rib.gap*(.5+.11*rib.bend)
        ridge-=rib.hollow*Math.exp(-26*(1-Math.cos(gutter)))*hollows
      }
      slope+=muscle*rib.offset*R/rib.length
      total+=muscle
    }
    const u=a-turn+twist*(t-1.4)
    const wave=.5+.5*(oval*Math.cos(2*u)+(.87-oval)*Math.cos(3*u+phase*.57)+.13*Math.cos(4*u-phase))
    let b=ridge+(wave-ridge)*lobes
    if(f.stem.cork){
      // Hold some fluting up to the crotch without twisting the join.
      b+=f.stem.cork*curl*ease(t-1)*(.125*Math.sin(5*u+.46*t)+.079*Math.sin(7*a+.8*t+phase))
    }
    values[i]=b
    sum+=b;peak=Math.max(peak,b)
    offsets[i]=slope/(total||1)
  }
  const fade=1-ease((t-2.23)/2.56)
  const mean=1+vigour*(model.reach*runout(t,.54)+model.swell*(1-q*q)**2)
  const crown=ribs.length===3&&model===profiles.beech?.3:0
  const strength=vigour*((model.crest+crown)*runout(t,.69)+.45*fade+.11*split)
  // Round the silver birch base below the first full bole section.
  const rounding=model===profiles.birch ? .135*(1-ease((t-.52)/.48)):0
  return {x,z,h,mean,values,offsets,fans,split,average:sum/n,scale:strength*(1-rounding)/(peak-sum/n||1)}
}

function sample(f,row,i){
  const {R,knots}=f.stem
  const {x,z,h,mean,values,offsets,average,scale}=row,a=-tau*i/values.length
  const prominence=(values[i]-average)*scale
  const n=values.length,k=Math.round(n*.041)
  const recess=((values[(i+k)%n]+values[(i+n-k)%n])*.5-values[i])*scale
  // A crest broadens as it enters the soil, particularly between flutes.
  const toe=row.fans?row.split*(.088+.149*Math.max(0,prominence)**2)-row.fans[i]:0
  const apron=(.5+.24*clamp(recess*2))*(1-ease((h-.052)/.295))
  let radius=mean+prominence-toe+apron,u=a,callus=0,shade=.5*clamp(2*recess)*(1-ease(h/2.3))
  if(f.stem.cork){
    const load=f.stem.cork
    const bay=clamp(.88-1.28*prominence)
    radius-=load*bay*(.59*(1-ease((h-.14)/.4))+.09*(1-ease(h/1.76)))
    u+=f.stem.twist*.43*(h-1)*Math.sin(Math.PI*clamp(h/f.stem.top))
  }
  // Divert the grain around a healed bud on the actual stem. Keeping
  // the warp in the chart avoids repeating the same knot up a bough.
  for(const knot of knots){
    if(Math.abs(h-knot.h)>3*knot.width)continue
    const dx=Math.sin(a-knot.a),dy=h-knot.h,w=knot.width
    const d=(2-2*Math.cos(a-knot.a)+.65*(dy+.16*dx)**2)/(w*w)
    if(d>9)continue
    const X=dx/w,Y=dy/w,slant=f.stem.phase*.26
    const eye=knot.socket?Math.sqrt(d)+.035*Math.sin(7*X+3*Y+a)+.073*X*Y+.41*slant*X:
      Math.sqrt(d)+.076*Math.sin(11*X+5*Y+a)+.21*X*Y+slant*X
    const rim=Math.exp(-38*(eye-.88)**2)*(.75+.25*Math.sin(9*X-3*Y+h))
    const incision=Math.exp(-66*(eye-.55)**2)*(.66+.34*Math.sin(7*X+3*a))
    // The cheeks roll towards an irregular, nearly vertical seam.
    const seam=X+(.16+slant)*Y+.044*Math.sin(10*Y+a)
    const bud=Math.exp(-18*seam*seam-4*Y*Y)
    // The buds around a burr make soft rolls. Only the old socket
    // has a deep central seam and a fully raised callus.
    const relief=knot.socket?.58:knot===knots[0]?1:.21
    if(f.stem.cork){
      // A healed socket retains a broad raised lip. Deep narrow cracks
      // belong in its bark, below the spacing of the bole rings.
      const roll=Math.exp(-11*(eye-.88)**2)
      const seam=Math.exp(-7*(X+.18*Y)**2-2.8*Y*Y)
      radius+=knot.rise*(.76*Math.exp(-.86*d)+relief*(.31*roll-.63*seam-.09*incision))
      if(knot.socket)callus=Math.max(callus,.28*rim)
      shade=Math.max(shade,relief*(.44*incision+.62*bud))
    }else{
      radius+=knot.rise*(Math.exp(-.91*d)+relief*(.43*rim-.86*bud-.4*incision))
      shade=Math.max(shade,relief*(.28*incision+.36*bud))
    }
    const divert=((.59-.31*Math.exp(-3*d))*dx+.084*dy)*Math.exp(-.74*d)
    // Only the healed branch parts the grain. The smaller burrs grow
    // under one rind and must not pull the chart over itself.
    u-=f.stem.cork?divert*(knot.socket?.79:.07):divert
  }
  // The host cuts the skirt at its grade. Let the surface keep
  // travelling outward below it, with no exposed caps in any direction.
  const length=R*(radius-2.2*Math.min(0,h))
  const grade=offsets[i]*length*(1-ease(h/2))
  const p=new Vector3(x+length*Math.cos(a),R*h+grade,z+length*Math.sin(a))
  const v=R*h-1.11*Math.tanh(Math.max(0,length-R)*.81)*(1-ease(h/1.53))
  return {p,u:R*u,v,shade:shade-callus}
}

// A small change in bearing can span a long distance on the steep
// side of a buttress. Give those flanks a share of the chart based on
// actual arc length, fading back to the vertical grain above the foot.
function spreadGrain(ring,R,h){
  const n=ring.length,arc=new Float64Array(n)
  for(let i=1;i<n;i++)arc[i]=arc[i-1]+ring[i-1].p.distanceTo(ring[i].p)
  const length=arc[n-1]+ring[n-1].p.distanceTo(ring[0].p)
  let drift=0
  for(let i=0;i<n;i++){
    arc[i]=i/n-arc[i]/length
    drift+=arc[i]/n
  }
  const blend=.82*tau*R*(1-ease(h/1.57))
  for(let i=0;i<n;i++)ring[i].u+=(arc[i]-drift)*blend
}

export function stemRings(f,level,emit){
  const {top,model}=f.stem
  const n=level<0?248:model===profiles.oak?168:model===profiles.birch?92:120
  const middle=f.stem.cork?[18,30,28,30,36,16,19,21,12]:[16,22,22,36,36,22,22,22,12]
  const heights=level===1?[-.16,.16,.35,.5,1,1.7,2.55,3.48,4.5]:
    [-.16,-.018,.016,.075,.16,.26,.36,.475,.635,.83,1.04,1.24,1.44,1.63,1.81,2,2.2,2.41,2.64,2.88,3.13,3.39,3.68,3.97,4.24,4.5]
  if(level!==1&&f.stem.knots.length){
    // Closely spaced buds share their parent's extra stations.
    const steps=f.stem.cork?3:6
    for(const {h,width,socket} of f.stem.knots){
      if(f.stem.cork ? !socket : width<.2)continue
      for(let i=-steps;i<=steps;i++){
        const y=(h+i*width*(f.stem.cork?.42:.23))*4.5/top
        if(y>0&&y<4.5&&heights.every(v=>Math.abs(v-y)>.03))heights.push(y)
      }
    }
    heights.sort((a,b)=>a-b)
    if(f.stem.cork&&level===0){
      // Redistribute the existing extra rings. A cluster of buds can
      // otherwise leave a long chord on the opposite side of the lip.
      const start=heights.findIndex(y=>y>=1.24),end=heights.length-1
      for(let j=start+1;j<end;j++)heights[j]=heights[start]+(heights[end]-heights[start])*(j-start)/(end-start)
    }
  }
  let reserve=0
  for(let j=0;j<heights.length;j++){
    const h=top*heights[j]/4.5
    // Pay for the descending roots from the rings they replace.
    if(f.stem.roots&&h<.44&&j+1<heights.length){
      reserve+=level===1?72:Math.max(h>.071&&h<.33?288:144,n)
      continue
    }
    // A very short clear stem can move the join up to a coarser ring.
    // Fund any extra samples for that join out of the same allowance.
    const usual=level===1?middle[j]:j===heights.length-1?n/2:n
    const count=reserve?Math.max(usual,4*f.stem.roots.length):usual
    reserve-=count-usual
    const row=section(f,h,count)
    const ring=Array.from({length:count},(_,i)=>sample(f,row,i))
    if(h<1.57)spreadGrain(ring,f.stem.R,h)
    emit(ring,reserve)
    reserve=0
  }
}
