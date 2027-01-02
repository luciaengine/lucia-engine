import * as T from 'three/webgpu'
import {identifyPlant} from './taxonomy.js'
import {contactPose} from './contact-node.js'
export {createPlantContacts} from './contacts.js'
export {createObstacleMask} from './surface.js'
import {surfaceReader} from './surface.js'
import {
  attribute, uniform, vec2, vec3, vec4, float, mix, sin, cos, smoothstep,
  dot, normalize, abs, length, max, min, fract, fwidth, positionGeometry, transformNormalToView
} from 'three/tsl'
import {
  random,cellSeed,tileKeyFor,finite,positive,fieldState,gustNode,centroid,pigment,maps,LeafMaterial,uploadPrefix
} from './foliage.js'
export {random,createGrassWind} from './foliage.js'
import {ribbons,grassProfiles} from './blades.js'
export {grassProfiles} from './blades.js'

// A progressive, wrapped best-candidate sequence. The first 50 samples of a
// tile have to work on their own at a distance. Build the points once for
// all fields. A tile shifts and reflects the pattern and adds its own jitter.
let pattern=new Float32Array()
function scatterPattern(count){
  if(pattern.length>=count*2)return pattern
  const n=2**Math.ceil(Math.log2(Math.max(32,count)))
  const pts=new Float32Array(2*n), next=new Int32Array(n)
  const randomPoint=random(0x91e10da5)
  let bins,side
  function insert(i){
    const index=Math.floor(pts[2*i]*side)+side*Math.floor(pts[2*i+1]*side)
    next[i]=bins[index]
    bins[index]=i
  }
  for(let i=0;i<n;i++){
    // The cell width is at least the largest distance we need to test.
    if(!i||i===4*side*side){
      side=i?side*2:1
      bins=new Int32Array(side*side).fill(-1)
      for(let j=0;j<i;j++)insert(j)
    }
    let best=-1
    for(let trial=0;trial<7;trial++){
      const x=Math.fround(randomPoint())%1,z=Math.fround(randomPoint())%1
      const cx=Math.floor(x*side), cz=Math.floor(z*side)
      let d2=1/(side*side)
      for(let b=cz-1;b<=cz+1&&d2>best;b++)for(let a=cx-1;a<=cx+1&&d2>best;a++){
        const key=(a&(side-1))+(b&(side-1))*side
        for(let j=bins[key];j>=0;j=next[j]){
          const dx=Math.abs(pts[2*j]-x), dz=Math.abs(pts[2*j+1]-z)
          d2=Math.min(d2,Math.min(dx,1-dx)**2+Math.min(dz,1-dz)**2)
        }
      }
      if(d2>best){
        best=d2
        pts[2*i]=x
        pts[2*i+1]=z
      }
    }
    insert(i)
  }
  pattern=pts
  return pts
}

// A clump can run along a bent spine or gather around a compact center.
// Only the broad and fine placement fields use this. No per-frame samples.
const axes=Array.from({length:64},(_,i)=>[Math.cos(i*Math.PI/32),Math.sin(i*Math.PI/32)])
function attract(point,spacing,strength,seed,extent){
  const u=point.x/spacing,v=point.z/spacing
  const ix=Math.floor(u),iz=Math.floor(v)
  let dx=0,dz=0,core=0,sum=0,overlap=0,layX=0,layZ=0
  // A center may occupy its entire cell. Its support is at most one cell,
  // so even at tile boundaries the same nine candidates always suffice.
  for(let x=ix-1;x<=ix+1;x++)for(let z=iz-1;z<=iz+1;z++){
    const h=cellSeed(seed,x,z)
    const a=x-u+((h&65535)+.5)/65536
    const b=z-v+((h>>>16)+.5)/65536
    const r2=a*a+b*b
    if(r2>=1)continue
    const form=Math.imul(h,0x68bc21eb)
    const radius=.64+((form>>>18)&255)*(.36/255)
    if(r2>=radius*radius)continue
    const axis=axes[form>>>26]
    const inv=1/radius
    const normal=(a*axis[0]+b*axis[1])*inv
    const along=(b*axis[0]-a*axis[1])*inv
    const elongation=((form>>>10)&255)/255
    const bow=(((form>>>2)&255)-127.5)*(.92/127.5)
    const falloff=1-r2*inv*inv
    const side=normal+bow*along*along*falloff
    const across=side*(1.14+elongation*1.35)
    const w=1-along*along-across*across
    if(w<=0)continue
    // Draw the roots across the spine more strongly than along it.
    const slide=.87-.63*elongation
    const pull=w*w*(.85+(form&3)*.05)*(1.56-.56*w)
    const cross=(side-normal*slide)*radius
    dx+=(a*slide+axis[0]*cross)*pull
    dz+=(b*slide+axis[1]*cross)*pull
    // The local tangent gives close neighbors a common lay along the bend.
    const slope=2*bow*along*(along*along-falloff)
    layX+=(axis[0]*slope-axis[1])*pull
    layZ+=(axis[1]*slope+axis[0])*pull
    overlap+=sum*pull
    sum+=pull
    core+=(1-core)*pull
  }
  // Soften the combined attraction where several spines meet. Only the
  // outer plot boundary attenuates displacement, never a streaming tile.
  const k=strength/(1+overlap)
  const ex=Math.max(0,1-(extent-Math.abs(point.x))/spacing)
  const ez=Math.max(0,1-(extent-Math.abs(point.z))/spacing)
  point.x+=dx*k*spacing*(1-ex*ex)
  point.z+=dz*k*spacing*(1-ez*ez)
  point.layX=k*layX
  point.layZ=k*layZ
  return core
}

// The painterly palette keeps the body of the blade in a single hue family.
const paintedTint=patch=>smoothstep(.285,.835,patch).mul(.64)

// Optional albedo for an existing, sufficiently tessellated host surface.
// Evaluate on vertices and let the host handle lighting and masking.
function ripen(tint,u){
  const age=u.ripe.mul(2)
  const straw=age.sub(1).saturate().mul(.82)
  const cured=float(1).sub(float(1).sub(straw).mul(float(1).sub(u.stress.mul(.84))))
  return mix(tint.mul(age.saturate()),1,max(cured,u.autumn.mul(.94)))
}

function cover(profile,style,xz,u){
  const {x:rawX,y:rawZ}=xz.add(vec2(profile.px,profile.pz))
  const x=rawX.add(sin(rawZ.mul(.91).add(rawX.mul(.42))).mul(.58))
  const z=rawZ.add(cos(rawX.mul(.73).sub(rawZ.mul(.37))).mul(.63))
  const patch=sin(x.mul(1.7).add(sin(z.mul(2)))).mul(.24)
    .add(cos(z.mul(2.7).add(x)).mul(.18)).add(sin(x.mul(6).sub(z.mul(5))).mul(.08))
    .mul(.82).add(.5)
  const lawn=style==='lawn'
  const tint=lawn?sin(rawZ.mul(3)).mul(.22).add(.41):style==='meadow'?patch.mul(patch):paintedTint(patch)
  const shade=sin(x.mul(1.4).add(sin(z.mul(1.6)))).add(cos(z.mul(1.35).sub(x.mul(.67))))
  const openness=smoothstep(-.88,.66,shade).mul(.41).add(.59)
  const upper=mix(pigment(profile.fresh),pigment(profile.dry),ripen(tint,u))
  return centroid(mix(pigment(profile.root),upper,lawn?.59:.54).mul(openness).mul(.78).mul(float(1).sub(u.wet.mul(.24))))
}

function bladeMaterial(style, profile, u, distance){
  const lawn=style==='lawn', art=style==='painterly'
  const root=attribute('root','vec4'), info=attribute('info','vec4'), shape=attribute('shape','vec4')
  const field=attribute('field','vec4')
  const ground=attribute('ground','vec4')
  const slope=ground.xy, sweepBias=ground.zw
  // Rising above a field retires fine rings as gently as walking away.
  const altitude=max(0,u.eye.y.sub(root.y).sub(2.6))
  const tileDistance=length(vec3(u.eye.xz.sub(field.zw),altitude))
  const uniformCut=(!lawn||profile.shortRange)&&!profile.growthNode
  const basal=uniformCut?max(0,shape.w.negate()):float(0)
  const lodScale=profile.lodScale
  const detail=lawn&&profile.fullUntil?
    smoothstep(profile.fullUntil*.56*lodScale,profile.fullUntil*lodScale,tileDistance):
    smoothstep(3.8*lodScale,6.2*lodScale,tileDistance)
  const cutDetail=uniformCut?float(1).sub(smoothstep(.26,.58,u.growth)):float(0)
  const simplify=max(detail,cutDetail)
  const level2=positionGeometry.y.add(positionGeometry.z.mul(simplify)), side=positionGeometry.x
  const flatten=smoothstep((profile.shortRange?1.64:lawn?5.4:8)*lodScale,(profile.shortRange?3.26:lawn?8.5:11)*lodScale,tileDistance)
  const ring=mix(level2,min(1,level2.mul(2)),flatten)
  // Fade by actual sample distance on the far edge of each tile. Culling
  // on the CPU stays conservative and the cutoff never exposes live blades.
  const radial=length(vec3(u.eye.xz.sub(root.xz),altitude))
  const keep=smoothstep(0,1.15,field.y.sub(max(tileDistance,radial)))
  const basalDistance=profile.shortRange?smoothstep(1.33*lodScale,2.52*lodScale,tileDistance):detail
  const basalFade=uniformCut?float(1).sub(basal.mul(max(basalDistance,smoothstep(.07,.26,u.growth)))):float(1)
  // Match the optional ground cover as the last samples thin out. Fade
  // transmission into Lambert response before blades leave the visible range.
  const distantCover=smoothstep(distance*.55,distance*.96,radial)
  // All vertices of one blade share four stable traits. The blade index is
  // independent of ring count, wind, distance, global time and draw order.
  const traits=fract(vec4(2.17,5.33,7.97,11.13).mul(shape.z.add(1).mul(abs(info.w).add(1.19))))
  const age=traits.x.sub(.5)
  const flex=traits.y.sub(.5)
  const leanSide=traits.z.sub(.5)
  const baseAxis=vec2(dot(shape.xy,info.xy),dot(shape.xy,vec2(info.y.negate(),info.x)))
  const axis=normalize(baseAxis.add(vec2(baseAxis.y.negate(),baseAxis.x).mul(leanSide.mul(.63))))
  const p=root.xz, d=length(u.eye.sub(root.xyz))
  const far=smoothstep(2.5,9,d)
  const nearTip=float(1).sub(smoothstep(.35,2.4,d))

  // One reversible growth clock. Local vigor and blade traits change the
  // rate between endpoints, never the seed, root or mature form.
  const g=profile.growthNode?profile.growthNode(p,u.growth,u.time).saturate():u.growth
  const vigor=field.x.sub(.6).mul(.64).add(abs(info.w).sub(.5).mul(.47)).add(age.mul(.34))
  const progress=g.add(g.mul(float(1).sub(g)).mul(vigor))
  const leafOut=smoothstep(.04,.76,progress)
  const stalk=lawn?float(0):max(0,shape.w).mul(info.w.lessThan(0).select(1,0)).mul(smoothstep(.55,.95,progress)).mul(float(1).sub(u.winter.mul(.76)))
  const variation=age.mul(profile.heightVariation)
  const stature=mix(float(lawn?.955:.825).add(variation),variation.mul(.68).add(1.27),stalk)
  const mature=root.w.mul(u.height).mul(stature)
  const burial=min(.008,root.w.mul(u.height).mul(.08))
  const stubble=min(mature,u.cut.mul(leanSide.mul(.065).add(1)).add(min(burial,u.cut)))
  const h=mix(stubble,mature,progress).mul(mix(1,.88,basal))
  const trimmed=lawn?float(0):float(1).sub(smoothstep(.042,.18,h))
  const coverMix=max(distantCover,trimmed.mul(smoothstep(.35,6.45,d)).mul(.92))
  const cut=side.mul(leanSide.mul(1.9)).add(1).mul(lawn?.019:.027)
  const t=ring.sub(cut.mul(smoothstep(.82,1,ring)))

  // Advect a shared world-space pressure field. Tall blades yield more and
  // respond a little later. Short stubble is stiffer, ears move as stems.
  const tall=smoothstep(.035,.47,h)
  const lag=tall.mul(.21).add(flex.mul(.048)).add(.04)
  const gust=gustNode(root,u,lag)
  const exposure=profile.shelter?attribute('windExposure','float'):float(1)
  const pressure=u.wind.mul(exposure)
  const flutter=sin(u.time.mul(4.2).add(info.x.mul(7)).add(age.mul(3))).mul(mix(lawn?.024:.020,.004,far))
  const give=mix(.23,lawn?.96:.90,tall).mul(flex.mul(.21).add(1)).mul(float(1).sub(stalk.mul(.55)))
  const wind=u.direction.mul(gust).add(axis.mul(flutter.mul(u.gusts))).mul(pressure).mul(give)
  const delta=p.sub(u.contact), radius=length(delta)
  const push=float(1).sub(smoothstep(.04,u.radius,radius)).mul(u.press)
  const reach=delta.div(max(radius,.035)).mul(push.mul(2.9))
  const lean=flex.mul(lawn?.48:.55).add(age.mul(.18)).add(lawn?.44:.54).mul(float(1).sub(stalk.mul(.48)))
  const bend=axis.mul(lean).add(sweepBias).mul(mix(.74,1,leafOut)).add(wind).add(reach)

  // Arc length stays constant through gusts. A contact can lay a tuft down
  // without moving its roots or stretching the tip into a spike.
  const bendSize=max(.001,length(bend))
  const dir=bend.div(bendSize)
  const sweep=min(2.42,bendSize.mul(1.78))
  const angle=sweep.mul(t)
  const r=h.mul(keep).div(sweep)
  const arc=sin(angle).mul(r)
  const offset=float(1).sub(cos(angle)).mul(r)
  // Fan out the canopy at a distance, never the roots. The base must stay
  // on the sampled surface when either the viewer or the wind moves.
  const spread=flex.mul(.90).add(.72).mul(lawn?.024:.042)
  const foot=axis.mul(mix(spread,flex.mul(.022).add(.048),basal))
  const fan=axis.mul(far.mul(t).mul(keep).mul(min(lawn?.034:.069,h.mul(.4))))
  const center=p.add(foot).add(fan).add(dir.mul(offset))
  const twist=t.mul(leanSide.mul(1.48).add(flex.mul(.94)))
  const across=vec2(axis.y.negate(),axis.x).mul(cos(twist)).add(axis.mul(sin(twist)))
  const view=u.eye.sub(root.xyz).div(max(.001,d))
  const glancing=smoothstep(.48,.95,abs(dot(view.xz,across)))
  const shoulder=mix(1,mix(lawn?.54:art?.60:.63,.85,far),smoothstep(.12,.76,t))
  const taper=lawn?float(.86):mix(.9,mix(float(art?.65:.68).sub(flex.mul(.16)),.7,far),leafOut)
  const tip=mix(1,shoulder,mix(.32,1,leafOut)).mul(mix(1,taper,smoothstep(.84,1,t)))
  const bladeScale=traits.w.sub(.5).mul(profile.widthVariation).add(.96)
  const width=float(profile.width*.5).mul(mix(bladeScale,art?1.82:2.35,smoothstep(1.6,13,d))).mul(mix(1,art?.55:.83,trimmed)).mul(keep).mul(basalFade).mul(smoothstep(0,.018,h))
  const plume=smoothstep(.73,.86,t).mul(float(1).sub(smoothstep(.88,1,t)))
  const stem=mix(art?.15:.235,.44,far).add(plume.mul(art?.32:.54))
  const silhouette=lawn?tip:mix(tip,stem,stalk)
  // Keep the shoulder legible when seen edge-on without rotating the root.
  const edgeScale=float(1).add(glancing.mul(lawn?.44:.65).mul(smoothstep(.08,.58,t)))
  const edgeOffset=across.mul(side.mul(width).mul(silhouette).mul(edgeScale))
  const xz=center.add(edgeOffset)
  const mat=new LeafMaterial({side:T.DoubleSide})

  // Both blade edges tilt towards a shallow central fold. Bias the canopy
  // normal toward the sampled surface at a distance for a coherent light field.
  // Both corners of a ribbon touch the sampled plane on sloping terrain.
  const rise=dot(foot.add(edgeOffset.mul(float(1).sub(t))),slope)
  mat.positionNode=vec3(xz.x,root.y.sub(burial).add(rise).add(arc),xz.y)
  if(u.contacts){
    const span=root.w.mul(u.height).mul(1.27+.34*profile.heightVariation).add(.13+profile.width*1.7)
    mat.positionNode=contactPose(u.contacts,mat.positionNode,root,slope,span)
  }
  const face=vec2(across.y,across.x.negate())
  const edge=across.mul(side.mul(art?.14:.29))
  const normalXZ=face.mul(cos(angle).mul(.32)).add(edge).sub(dir.mul(sin(angle).mul(.21)))
  const nxz=mix(normalXZ,slope.negate(),smoothstep(.85,6.8,d).mul(.84)).sub(slope.mul(.26)).sub(sweepBias.mul(1.15))
  const continuous=mix(nxz,slope.mul(-.81),coverMix)
  mat.normalNode=normalize(centroid(transformNormalToView(vec3(continuous.x,.81,continuous.y))))
  if(u.translucency){
    // The light coming through a ribbon sees its actual inclination.
    // Cross the width with the tangent of the bent arc. The averaged
    // ground normal above is only for reflected canopy light.
    const horizontal=face.mul(cos(angle))
    const vertical=dot(face,dir).mul(sin(angle)).negate()
    const blade=vec3(horizontal.x,vertical,horizontal.y)
    mat.bladeNormalNode=normalize(centroid(transformNormalToView(blade)))
  }

  // Per-tuft pigment and occlusion, never a baked light direction.
  const patch=info.z.add(age.mul(lawn?.045:.115)).saturate()
  const base=pigment(profile.root)
  const fresh=pigment(profile.fresh), dry=pigment(profile.dry)
  // Reserve the warmest paint for exposed blade tips. The darker body
  // stays green under both cool skylight and a warm directional light.
  const accent=art?smoothstep(.46,.93,t).mul(leafOut).mul(field.x).mul(float(1).sub(coverMix)).mul(.35):null
  const tint=art?paintedTint(patch).add(accent):lawn?patch:patch.mul(patch)
  const high=mix(fresh,dry,ripen(tint,u))
  // Filter the vertical contrast of distant foliage, preserving its broad
  // pigment patches even when several leaves occupy the same screen pixel.
  const canopy=mix(smoothstep(.52,lawn?4.4:4.65,d).mul(lawn?.74:.67),.82,glancing.mul(lawn?.72:.90))
  const level=mix(art?smoothstep(.14,.55,t).mul(.67).add(smoothstep(.63,.91,t).mul(.33)):t.pow(.88),.65,canopy)
  const openness=field.x.mul(.52).add(.48)
  const occlusion=mix(mix(.48,1,smoothstep(.08,.96,t)),.80,canopy).mul(openness).mul(float(1).sub(push.mul(.48)))
  // Keep the brightest grain on the wide part of the ear. An unfiltered
  // highlight on the narrow end flashes as stems cross a darker clump.
  const grain=stalk.mul(plume).mul(mix(.72,.18,smoothstep(.8,4.1,d))).mul(float(1).sub(glancing.mul(.35)))
  const leaf=mix(mix(base,high,level),vec3(.78,.57,.23),grain).mul(occlusion)
  const coverColor=mix(base,high,lawn?.59:.54).mul(openness).mul(.78)
  // Dew coats exposed upper leaves first. Dry pigment persists after a shower.
  const wet=u.wet.mul(mix(t,.7,canopy).mul(.45).add(.55))
  const albedo=mix(leaf,coverColor,coverMix).mul(float(1).sub(wet.mul(.28)))
  const uv=centroid(vec2(side,nearTip)).clamp(-1,1)
  const rib=float(1).sub(smoothstep(.015,.16,abs(uv.x)))
  const fold=uv.x.mul(.22).add(rib.mul(.18)).add(abs(uv.x).pow(4).mul(.12))
  // Average the fine rib and edge when they cover less than a few pixels.
  const blur=smoothstep(.26,1.05,fwidth(uv.x))
  const filtered=mix(fold,.04,blur)
  mat.colorNode=centroid(albedo).mul(art?1:filtered.mul(uv.y).add(1))
  const thin=mix(t.mul(t),.46,canopy).mul(lawn?.30:art?.49:.98).mul(mix(1,.17,trimmed)).mul(mix(.92,.67,far)).add(.08)
  mat.surface(thin.mul(float(1).sub(coverMix)).mul(float(1).sub(u.stress.mul(.34))),
    mix(openness.mul(.78).add(.22),1,coverMix),coverMix,wet.mul(float(1).sub(far.mul(.73))),
    {u,species:style,vein:art?null:rib.mul(blur.oneMinus()).mul(uv.y)})
  mat.fieldNode=maps(u,gust.mul(pressure),patch,push,wet,u.stress,u.ripe)
  return mat
}

/**
 * Local coordinates in metres, Y up. Supply the same height and mask functions
 * used by the host ground. The returned group may be parented or transformed.
 */
export function createGrass(options={}){
  const {
    heightAt=()=>0, seed=713, style=0, quality=1, extent=18, densityAt=()=>1, heightScaleAt,
    windExposureAt, pigmentAt, shadeAt, growthNode, growth=1, cutHeight,
    receiveShadow=true, castShadow=false, density=1, windDirection=[.93,.36], distance=22
  }=options
  const name=typeof style==='number'?Object.keys(grassProfiles)[style]:style
  if(!Object.hasOwn(grassProfiles,name)) throw new RangeError('Unknown grass style')
  const lawn=name==='lawn'
  const profile={...grassProfiles[name]}
  for(const key of Object.keys(profile)) if(options[key]!=null)profile[key]=options[key]
  const {clumping,seedHeads}=profile
  const {patchSize=2.65,clumpSize=.46}=options
  if(finite(seedHeads,'seedHeads')<0||seedHeads>1)throw new RangeError('seedHeads must be in [0,1]')
  positive(patchSize,'patchSize')
  positive(clumpSize,'clumpSize')
  if(finite(clumping,'clumping')<0||clumping>1)throw new RangeError('clumping must be in [0,1]')
  profile.shortRange=lawn&&options.shortRange===true
  // Scale the shader's ring collapse and the CPU draw ranges together.
  profile.lodScale=quality===2?1.2:1
  profile.fullUntil=lawn?(quality===2?(profile.shortRange?1.84:3.1):0):6.2
  profile.shelter=windExposureAt!=null
  profile.growthNode=growthNode
  for(const [key,fn] of Object.entries({heightAt,densityAt,heightScaleAt,windExposureAt,pigmentAt,shadeAt,growthNode})){
    if(fn!=null&&typeof fn!=='function')throw new TypeError(key+' must be a function')
  }
  for(const key of ['height','width']) positive(profile[key],key)
  for(const key of ['heightVariation','widthVariation']){
    if(finite(profile[key],key)<0||profile[key]>1)throw new RangeError(key+' must be in [0,1]')
  }
  positive(extent,'extent')
  positive(distance,'distance')
  positive(density,'density')
  finite(seed,'seed')
  // Anchor the palette at the default seed (no translation). Offset all
  // other habitats together, so terrain color and blades stay registered.
  const phases=random(cellSeed(seed,59,103)), origin=random(cellSeed(713,59,103))
  profile.px=(phases()-origin())*64
  profile.pz=(phases()-origin())*64
  const group=new T.Group(), slots=[]
  group.name='Grass · '+name
  identifyPlant(group,name)
  const state=fieldState(group,windDirection,profile.height,options)
  const {u,setConditions}=state
  u.cut=uniform(profile.cutHeight)
  function setGrowth(progress,cut=u.cut.value){
    if(finite(progress,'growth')<0||progress>1)throw new RangeError('growth must be in [0,1]')
    if(finite(cut,'cutHeight')<0)throw new RangeError('cutHeight must be nonnegative')
    u.growth.value=progress
    u.cut.value=cut
  }
  setGrowth(growth,cutHeight)
  let material=bladeMaterial(name,profile,u,distance)
  const template=ribbons()
  // Switching between a whole field and a local cut changes the shader graph,
  // never placement. Progress itself is just a uniform in either graph.
  function setGrowthNode(fn=null){
    if(disposed||fn===(profile.growthNode??null))return
    if(fn!==null&&typeof fn!=='function')throw new TypeError('growthNode must be a function')
    const previous=material
    material=bladeMaterial(name,{...profile,growthNode:fn},u,distance)
    profile.growthNode=fn
    for(const slot of slots)slot.mesh.material=material
    previous.dispose()
  }
  const site={x:0,z:0,layX:0,layZ:0}
  const falloff=profile.shortRange?.285:lawn?.058:.11
  const fullRange=(profile.shortRange?1.54:2.6)*profile.lodScale
  const size=profile.shortRange?1.92:3, count=Math.ceil(extent/size)
  const candidates=Math.ceil(size*size*(quality?143:78)*(lawn?2:1)*density)
  const points=scatterPattern(candidates)
  const clampToField=n=>Math.max(-extent,Math.min(extent,n))
  const surface=surfaceReader(options.surfaceAt)
  const sample=(x,z)=>finite(heightAt(x,z),'heightAt result')
  const stride=profile.shelter?17:16
  const active=new Map()
  const tileKey=tileKeyFor(count)
  const wide=Math.min(extent,distance)>15
  const capacities=[Math.ceil(candidates/12),Math.ceil(candidates/3),candidates]
  if(wide)capacities.unshift(Math.ceil(candidates/48))
  const available=capacities.map(()=>[])
  const margin=size*Math.SQRT1_2
  let anchorX,anchorZ,ordered
  // Reinvest some of the one-segment savings into coverage on distant ridges.
  const startFar=lawn?7.5:9
  const wanted=d=>Math.ceil(candidates/(1+falloff*Math.max(0,d-.42*Math.max(0,d-startFar)-fullRange)**2))

  // One stable set of vertex bindings per slot. Slots are reused when the
  // camera crosses the field, so the complete terrain never has to be baked.
  function allocate(level,capacity=capacities[level]){
    const g=new T.InstancedBufferGeometry()
    const buffer=new T.InstancedInterleavedBuffer(new Float32Array(capacity*stride),stride)
    g.setAttribute('position',template.position)
    g.setAttribute('shape',template.shape)
    g.setIndex(template.index)
    g.setAttribute('root',new T.InterleavedBufferAttribute(buffer,4,0))
    g.setAttribute('info',new T.InterleavedBufferAttribute(buffer,4,4))
    g.setAttribute('field',new T.InterleavedBufferAttribute(buffer,4,8))
    g.setAttribute('ground',new T.InterleavedBufferAttribute(buffer,4,12))
    if(profile.shelter)g.setAttribute('windExposure',new T.InterleavedBufferAttribute(buffer,1,16))
    g.boundingBox=new T.Box3()
    g.boundingSphere=new T.Sphere()
    const mesh=new T.Mesh(g,material)
    identifyPlant(mesh,name)
    mesh.receiveShadow=receiveShadow
    mesh.castShadow=castShadow
    mesh.raycast=()=>{} // The GPU deforms a template. Pick the host terrain instead.
    mesh.visible=false
    if(!wide||level<0)group.add(mesh)
    const slot={g,mesh,buffer,lod:-1,level}
    slots.push(slot)
    return slot
  }

  function release(slot){
    if(!slot)return
    slot.mesh.visible=false
    slot.g.instanceCount=0
    slot.buffer.clearUpdateRanges()
    available[slot.level].push(slot)
  }

  // Keep bindings fixed on the GPU. A tile changes slots only when it needs
  // a larger prefix, or is comfortably far enough to give a large slot back.
  function reserve(tile,d,limit){
    const old=tile.slot
    if(old&&limit<=old.buffer.count&&(!old.level||wanted(d-2)>capacities[old.level-1]))return old
    const n=wanted(d-.85)
    let level=0
    while(n>capacities[level])level++
    const slot=available[level].pop()??allocate(level)
    if(old){
      if(tile.next>slot.buffer.count){
        const {accepted,rng}=tile.checkpoints[level]
        tile.next=slot.buffer.count
        tile.accepted=accepted
        tile.rng=rng.copy()
      }
      if(tile.accepted){
        const end=tile.accepted*stride
        slot.buffer.array.set(old.buffer.array.subarray(0,end))
        slot.buffer.addUpdateRange(0,end)
        slot.buffer.needsUpdate=true
        slot.g.boundingBox.copy(old.g.boundingBox)
        slot.g.boundingSphere.copy(old.g.boundingSphere)
      }
      release(old)
    }
    tile.slot=slot
    return slot
  }

  // A wide sward can have hundreds of tiles with only a few remaining
  // tufts each. Gather the visible one-segment blades into bounded pages.
  // This is the original instance stream, with no second set of plants.
  const pages=[],pageSize=Math.max(2048,candidates),compact=wide&&options.cullTufts===true
  const ranges=[[0,template.full],[template.full,template.reduced],[template.full+template.reduced,template.distant],
    [template.full+template.reduced+template.distant,template.cropped]]
  const probe=new T.Sphere(),current=[]
  const clip=new T.Matrix4(),previous=new T.Matrix4(),frustum=new T.Frustum()
  let cursor=0,boundsDirty=true
  function gather(slot,count,lod){
    if(!count||!frustum.intersectsBox(slot.g.boundingBox))return
    let page=current[lod]
    if(!page||page.used+count>pageSize){
      if(!pages[cursor]){
        const fresh=allocate(-1,pageSize)
        fresh.used=0;fresh.range={start:0,count:0}
        pages.push(fresh)
      }
      page=current[lod]=pages[cursor++]
      page.g.setDrawRange(...ranges[lod])
      page.mesh.name=lod===2?'Grass · distant':'Grass · near'
    }
    if(!page.used)page.g.boundingBox.makeEmpty()
    page.g.boundingBox.union(slot.g.boundingBox)
    const a=slot.buffer.array,b=page.buffer.array,off=page.used*stride
    // At walking height a near tile can surround the camera. Its bounding
    // sphere admits thousands of tufts behind or below the lens. Bound each
    // whole tuft by its longest possible arc, including fan and sloping foot.
    if(compact){
      const base=.13+profile.width*1.7,tall=1.27+.34*profile.heightVariation
      for(let i=0;i<count*stride;i+=stride){
        probe.center.fromArray(a,i)
        probe.radius=base+u.height.value*a[i+3]*tall+(.06+profile.width*1.2)*Math.hypot(a[i+12],a[i+13])
        if(!frustum.intersectsSphere(probe))continue
        const to=page.used++*stride
        for(let k=0;k<stride;k++)b[to+k]=a[i+k]
      }
      return
    }
    // A view of the filled part would be a new object on every picture.
    if(count===slot.buffer.count)b.set(a,off)
    else for(let i=0,n=count*stride;i<n;i++)b[off+i]=a[i]
    page.used+=count
  }
  function finishPages(){
    for(const page of pages){
      const {g,mesh,buffer,used}=page
      g.instanceCount=used
      mesh.visible=used>0
      if(!used)continue
      g.boundingBox.getBoundingSphere(g.boundingSphere)
      uploadPrefix(buffer,page.range,used*stride)
    }
  }

  function moveWindow(ax,az){
    anchorX=ax
    anchorZ=az
    const radius=(distance+margin)/size
    for(const [key,tile] of active){
      if(Math.hypot(tile.x-ax,tile.z-az)<=radius) continue
      release(tile.slot)
      active.delete(key)
    }
    const limit=Math.ceil(radius)
    for(let x=Math.max(-count,ax-limit);x<=Math.min(count-1,ax+limit);x++){
      for(let z=Math.max(-count,az-limit);z<=Math.min(count-1,az+limit);z++){
        const key=tileKey(x,z)
        if(Math.hypot(x-ax,z-az)>radius||active.has(key))continue
        const rng=random(cellSeed(seed,x,z))
        active.set(key,{x,z,cx:(x+.5)*size,cz:(z+.5)*size,rng,
          shiftX:rng(),shiftZ:rng(),flipX:rng()>.5,flipZ:rng()>.5,next:0,accepted:0,
          bounds:new T.Box3(),reach:0,slot:null,checkpoints:[]})
      }
    }
    if(compact){
      const d=t=>(t.x-ax)**2+(t.z-az)**2
      ordered=[...active.values()].sort((a,b)=>d(a)-d(b))
    }
  }

  const point=new T.Vector3()
  function grow(tile,limit){
    const {x,z,cx,cz,rng,bounds}=tile
    const {buffer}=tile.slot
    const first=tile.accepted
    for(;tile.next<limit;tile.next++){
      const i=tile.next
      // Retain the RNG state at capacity boundaries, including rejected roots.
      for(let j=0;j<capacities.length-1;j++){
        if(i===capacities[j])tile.checkpoints[j]={accepted:tile.accepted,rng:rng.copy()}
      }
      const jitter=Math.min(.004,.19/Math.sqrt(i+1))
      const rx=(tile.shiftX+points[i*2]+rng()*jitter)%1
      const rz=(tile.shiftZ+points[i*2+1]+rng()*jitter)%1
      site.x=(x+(tile.flipX?1-rx:rx))*size
      site.z=(z+(tile.flipZ?1-rz:rz))*size
      const angle=rng()*6.283
      const scale=rng(), tint=rng(), detail=rng()*4294967296, pick=rng()
      // Independent, repeatable traits and head selection from one 32-bit draw.
      const variant=((detail>>>16)+.5)/65536, roll=((detail&65535)+.5)/65536
      if(Math.abs(site.x)>extent||Math.abs(site.z)>extent)continue
      const startX=site.x,startZ=site.z
      let densityBias=0,tiltX=0,tiltZ=0
      if(clumping){
        const island=attract(site,patchSize,clumping*.84,seed^0x39cd4571,extent)
        const islandX=site.x,islandZ=site.z,layX=site.layX,layZ=site.layZ
        // Ease off the fine pull inside a dense patch to keep the two
        // scales from collapsing the same roots onto each other.
        const tuft=attract(site,clumpSize,clumping*.66*(1-.38*island),seed^0x72a59421,extent)
        // A drift along each group, with smaller sprays at its shoulders.
        tiltX=1.42*(startX-islandX)/patchSize+1.15*(islandX-site.x)/clumpSize+.40*layX+.31*site.layX
        tiltZ=1.42*(startZ-islandZ)/patchSize+1.15*(islandZ-site.z)/clumpSize+.40*layZ+.31*site.layZ
        densityBias=(island*.57+tuft*.43-.46)*clumping
      }
      const a=site.x,b=site.z
      // Apply the host mask AFTER attraction. No roots slide onto paths.
      if(pick>=finite(densityAt(a,b),'densityAt result'))continue
      // Optional host cut / growth map, independent of scatter and pigment.
      const factor=heightScaleAt==null?1:finite(heightScaleAt(a,b),'heightScaleAt result')
      if(factor<0)throw new RangeError('heightScaleAt must return a nonnegative multiplier')
      if(!factor)continue
      let y,sx,sz
      if(surface){
        const root=surface(a,b)
        y=root.height;sx=root.sx;sz=root.sz
      }else{
        y=sample(a,b)
        const left=clampToField(a-.03),right=clampToField(a+.03)
        const front=clampToField(b-.03),back=clampToField(b+.03)
        sx=(sample(right,b)-sample(left,b))/(right-left)
        sz=(sample(a,back)-sample(a,front))/(back-front)
      }
      // Warp slow changes in pigment and growth to avoid a repeating grid.
      const rawX=a+profile.px,rawZ=b+profile.pz
      const px=rawX+.58*Math.sin(rawZ*.91+rawX*.42)
      const pz=rawZ+.63*Math.cos(rawX*.73-rawZ*.37)
      // Pigment and vigor share a habitat, not a single scalar. Tall grass
      // can be green, dry blades can be short, and lawns stay close-cut.
      const mass=.5+.24*Math.sin(px*1.7+Math.sin(pz*2))+.18*Math.cos(pz*2.7+px)+.08*Math.sin(6*px-5*pz)
      const vigor=.24*Math.sin(px*1.19+pz*.81)+.17*Math.cos(px*2.3-pz*.61)
      const h=factor*Math.max(.31,(lawn?1:.92)+profile.heightVariation*((scale-.5)*(lawn?.55:.87)+vigor+densityBias*.93))
      const shade=shadeAt?finite(shadeAt(a,b),'shadeAt result'):Math.sin(px*1.4+Math.sin(pz*1.6))+Math.cos(pz*1.35-px*.67)
      const angleSin=Math.sin(angle),angleCos=Math.cos(angle)
      const exposure=Math.min(1,Math.max(0,(shade+.88+.21*angleSin)*.65))
      const openness=.21+.79*exposure*exposure*(3-2*exposure)
      const maxBlade=(lawn?.955:.825)+profile.heightVariation*.5
      // Group seed heads by maturity without changing any leaf traits when
      // the host adjusts the target fraction. Encode presence as a sign bit.
      const maturity=T.MathUtils.clamp((mass-.5)*1.25+densityBias*.85+vigor*.85,-1,1)
      const head=!lawn&&roll<seedHeads*(1+(1-seedHeads)*maturity)
      const bladeLength=h*(head?1.27+profile.heightVariation*.34:maxBlade)
      tile.reach=Math.max(tile.reach,bladeLength)
      // Account for local slope and the full reach of any wind or contact bend.
      const rise=(.06+profile.width*1.2)*Math.hypot(sx,sz)
      bounds.expandByPoint(point.set(a,y-rise,b))
      bounds.expandByPoint(point.set(a,y+rise,b))
      const basePigment=lawn?.36+.22*Math.sin(rawZ*3)+.10*tint:T.MathUtils.clamp(mass*.82+tint*.18-densityBias*.12,0,1)
      const pigment=pigmentAt?T.MathUtils.clamp(finite(pigmentAt(a,b,basePigment),'pigmentAt result'),0,1):basePigment
      const rank=fullRange+Math.sqrt((candidates/(i+.5)-1)/falloff)
      const end=Math.min(distance,rank+(.42/.58)*Math.max(0,rank-startFar))
      const start=stride*tile.accepted++
      const data=buffer.array
      data[start]=a;data[start+1]=y;data[start+2]=b;data[start+3]=h
      data[start+4]=angleSin;data[start+5]=angleCos;data[start+6]=pigment
      data[start+7]=head?-variant:variant;data[start+8]=openness;data[start+9]=end
      data[start+10]=cx;data[start+11]=cz;data[start+12]=sx;data[start+13]=sz
      data[start+14]=tiltX;data[start+15]=tiltZ
      if(profile.shelter)data[start+16]=T.MathUtils.clamp(finite(windExposureAt(a,b),'windExposureAt result'),0,1)
    }
    if(tile.accepted===first)return
    buffer.addUpdateRange(first*stride,(tile.accepted-first)*stride)
    buffer.needsUpdate=true
    updateBounds(tile)
  }
  function updateBounds(tile){
    const {g}=tile.slot
    g.boundingBox.copy(tile.bounds).expandByScalar(.13+profile.width*1.7+u.height.value*tile.reach)
    g.boundingBox.getBoundingSphere(g.boundingSphere)
  }
  function setHeight(meters){
    positive(meters,'height')
    if(meters===u.height.value)return
    u.height.value=meters
    boundsDirty=true
    for(const tile of active.values())if(tile.accepted)updateBounds(tile)
  }
  let disposed=false, deferred=false, lastX, lastY, lastZ, lastShort
  function update(camera,time,wind=.65,contact=null,debug=false,growBudget=Infinity){
    if(disposed)return
    if(!(growBudget>0))throw new RangeError('growBudget must be positive')
    const eye=state.update(camera,time,wind,contact,debug)
    if(!profile.growthNode&&u.growth.value===0&&u.cut.value===0){
      if(lastX!==undefined)for(const slot of slots)slot.mesh.visible=false
      lastX=lastZ=undefined
      return
    }
    const short=(!lawn||profile.shortRange)&&!profile.growthNode&&u.growth.value<=.26
    const still=!deferred&&eye.x===lastX&&eye.y===lastY&&eye.z===lastZ&&lastShort===short
    if(wide){
      clip.multiplyMatrices(camera.projectionMatrix,camera.matrixWorldInverse).multiply(group.matrixWorld)
      if(still&&!boundsDirty&&clip.equals(previous))return
      previous.copy(clip)
      frustum.setFromProjectionMatrix(clip,camera.coordinateSystem,camera.reversedDepth)
      cursor=0;current.length=0
      for(const page of pages)page.used=0
      boundsDirty=false
    }else if(still)return
    lastShort=short
    lastX=eye.x
    lastY=eye.y
    lastZ=eye.z
    const ax=Math.floor(eye.x/size),az=Math.floor(eye.z/size)
    if(ax!==anchorX||az!==anchorZ)moveWindow(ax,az)
    // Distant tiles share the budget. Anything left over resumes next update.
    let spent=0
    deferred=false
    for(const tile of ordered??active.values()){
      const radial=Math.hypot(eye.x-tile.cx,eye.z-tile.cz)
      if(radial>=distance){
        if(tile.slot)tile.slot.mesh.visible=false
        continue
      }
      // A budgeted compact field can have hundreds of unstarted tiles.
      // Delay their buffers too. Existing tiles still need culling and LOD.
      if(compact&&!tile.slot&&spent>=growBudget){deferred=true;continue}
      const limit=wanted(radial)
      const slot=reserve(tile,radial,limit)
      const {g,mesh,buffer}=slot
      if(tile.next<limit){
        const target=Math.min(buffer.count,wanted(radial-.85))
        if(!compact&&radial<=6||growBudget===Infinity)grow(tile,target)
        else{
          if(spent<growBudget){
            const before=tile.next
            // A minimum step avoids tiny uploads at the end of the budget.
            grow(tile,Math.min(target,before+Math.max(200,Math.floor(growBudget-spent))))
            spent+=tile.next-before
          }
          if(tile.next<limit)deferred=true
        }
      }
      // Take the highest foot in the tile. The shader must finish its
      // transition on every blade before the CPU retires a draw range.
      const rise=Math.max(0,eye.y-tile.bounds.max.y-2.601)
      const d=rise?Math.hypot(radial,rise):radial
      // End distances are sorted by candidate rank, including masked tiles.
      let lo=0,hi=tile.accepted
      while(lo<hi){
        const mid=(lo+hi)>>>1
        if(buffer.array[mid*stride+9]>d)lo=mid+1
        else hi=mid
      }
      g.instanceCount=lo
      mesh.visible=lo>0
      // The same cropped index range fills a freshly mown pasture up
      // close. Basal shoots have faded before the cheaper range takes over.
      const range=d/profile.lodScale
      const closeCut=short&&range<(profile.shortRange?2.52:6.2)
      const lod=range>=(profile.shortRange?3.26:lawn?8.5:11)?2:closeCut?3:range>=profile.fullUntil?1:0
      if(wide&&(compact||lod===2)){
        mesh.visible=false
        gather(slot,lo,lod)
        continue
      }
      if(wide&&!mesh.parent)group.add(mesh)
      if(lod!==slot.lod){
        g.setDrawRange(...ranges[lod])
        slot.lod=lod
      }
    }
    if(wide)finishPages()
  }
  function dispose(){
    if(disposed) return
    disposed=true
    group.removeFromParent()
    for(const {g,mesh} of slots){
      mesh.removeFromParent()
      g.dispose()
    }
    active.clear()
    ordered=null
    for(const pool of available)pool.length=0
    slots.length=pages.length=0
    material.dispose()
  }
  return {group,update,get pending(){return deferred},setGrowth,setGrowthNode,setHeight,setConditions,dispose,groundColorNode:xz=>cover(profile,name,xz,u)}
}
