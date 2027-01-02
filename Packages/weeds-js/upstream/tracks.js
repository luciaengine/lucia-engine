import {abs, floor, float, max, mix, sin, smoothstep, varying} from 'three/tsl'
import {finite,positive,unit} from './foliage.js'

const clamp=(value,min=0,max=1)=>Math.max(min,Math.min(max,value))

function smooth(a,b,value){
  const t=clamp((value-a)/(b-a))
  return t*t*(3-2*t)
}

/**
 * Build a deterministic pair of soft wheel tracks on a local XZ plane.
 * Coordinates are meters, with Z following the lane. For vineyard rows, each
 * aisle repeats at rowSpacing and stocks sit halfway between lane centers.
 * All callbacks are sampled only when a host places vegetation.
 *
 * sample() exposes local XZ coordinates, laneCenterX/trackCenterX, signed
 * lateral and rutLateral, fixed stockX/stockDistance, rut/core/rutSoil/
 * stockSoil/soil masks, median/shoulder/edge/stock masks, patch/continuity/
 * gapBand, laneParity/alley/alleySoil, grass/height/weeds/weedHeight, and
 * pigment/tone/earthTone.
 */
export function createTrackProfile(options={}){
  const {
    seed=713,rowSpacing=0,wear=.75,moisture=.43,
    alleys:alleyOption='grass',paintMaskAt,coverAt,heightMaskAt,paintMaskNode
  }=options
  finite(seed,'seed')
  finite(rowSpacing,'rowSpacing')
  if(rowSpacing<0)throw new RangeError('rowSpacing must be nonnegative')
  unit(wear,'wear')
  unit(moisture,'moisture')
  if(alleyOption!=='grass'&&alleyOption!=='alternate')throw new RangeError("alleys must be 'grass' or 'alternate'")
  for(const [name,fn] of Object.entries({paintMaskAt,coverAt,heightMaskAt,paintMaskNode})){
    if(fn!=null&&typeof fn!=='function'&&name!=='paintMaskNode')throw new TypeError(name+' must be a function')
  }
  if(paintMaskNode!=null&&typeof paintMaskNode!=='function'&&!paintMaskNode.isNode&&!Number.isFinite(paintMaskNode)){
    throw new TypeError('paintMaskNode must be a TSL node, number, or function')
  }

  const repeating=rowSpacing>0
  // A worked alley still holds isolated green shoots, particularly
  // where the soil is less disturbed. Reuse the same patch mask.
  const worked=.68
  const alternateAlleys=repeating&&alleyOption==='alternate'
  const alleys=alternateAlleys?'alternate':'grass'
  const gauge=options.gauge==null
    ?repeating?clamp(rowSpacing*.52,.48,1.78):1.48
    :positive(options.gauge,'gauge')
  const width=options.width==null
    ?repeating?clamp(rowSpacing*.14,.16,.36):.36
    :positive(options.width,'width')
  const phase=((seed*.6180339887498949)%1+1)%1*Math.PI*2
  const wanderAmplitude=repeating?clamp(rowSpacing*.045,.04,.12):.64
  // When either paint option is used, pass its TSL counterpart as well so
  // CPU placement and the underlying ground shader see the same mask.
  const paintAt=paintMaskAt??coverAt

  const fieldCpu=(x,z)=>{
    finite(x,'x');finite(z,'z')
    const slow=Math.sin(z*.105-phase*.91)
    const broad=Math.sin(z*.25+phase+.35*slow)
    const wander=wanderAmplitude*(.67*broad+.33*slow)
    const laneIndex=repeating?Math.floor((x-wander)/rowSpacing+.5):0
    const laneCenterX=laneIndex*rowSpacing+wander
    const lateral=x-laneCenterX
    const side=lateral<0?-1:1
    const rutLateral=lateral-side*gauge*.5
    const rutDistance=Math.abs(rutLateral)

    // Two shared, low-frequency bands move the paired ruts together. The
    // shorter bands only fray the edges; they never make isolated noise dots.
    const middle=Math.sin(z*.78+lateral*1.25-phase*.73)
    const fine=Math.sin(z*1.9-lateral*3.2+phase*1.71)
    const gapHigh=Math.sin(z*1.9+phase*1.71+.30*Math.sin(z*.43+phase*.31)
      +.17*Math.sin(z*.83-phase*.57)+Math.sin(lateral*1.25)*.36)
    const gapBand=.5+.5*(gapHigh*.78+middle*.22)
    const edgeWarp=.040*middle+.022*fine
    const edgeDistance=Math.max(0,rutDistance+edgeWarp)
    const patch=clamp(.5+.22*broad+.16*middle+.08*fine)
    const continuity=(.82+.18*(broad*.5+.5))*smooth(.10,.28,gapBand)
      *(1.08+.10*moisture)
    const outer=width*.5+.10+moisture*.05
    const inner=width*.32
    const rut=1-smooth(inner,outer,edgeDistance)
    const core=1-smooth(inner*.5,inner*1.5,edgeDistance)
    const paint=paintAt?unit(finite(paintAt(x,z),'paintMaskAt result'),'paintMaskAt result'):1
    const heightMask=heightMaskAt?unit(finite(heightMaskAt(x,z),'heightMaskAt result'),'heightMaskAt result'):1
    const medianEdge=Math.max(0,gauge*.5-outer)
    const median=repeating
      ?1-smooth(Math.max(0,medianEdge-.06),medianEdge+.12,Math.abs(lateral))
      :1-smooth(gauge*.12,gauge*.43,Math.abs(lateral))
    const stockX=repeating?(Math.floor(x/rowSpacing)+.5)*rowSpacing:NaN
    const stockDistance=repeating?Math.abs(x-stockX):Infinity
    const stockClearance=repeating?smooth(.07,.32,stockDistance):1
    const laneParity=repeating?Math.abs(laneIndex%2):0
    const alley=alternateAlleys?laneParity*stockClearance:0
    const rutSoil=clamp(wear*continuity*(1.08+.10*moisture)*(rut*.62+core*.38)*paint*(.24+.76*stockClearance))
    const stockSoil=repeating?paint*(1-smooth(.07,.32,stockDistance)):0
    const baseSoil=Math.max(rutSoil,stockSoil)
    const alleySoil=alley*paint*(worked+.22*(patch-.5))*(1-baseSoil)
    const soil=clamp(baseSoil+alleySoil)
    const shoulder=smooth(gauge*.5+outer*.65,gauge*.5+outer+.55,Math.abs(lateral))
    const edgeBand=smooth(inner*.5,outer*.60,edgeDistance)
      *(1-smooth(outer*.75,outer+.34,edgeDistance))
    const middleDrift=1-smooth(.055,gauge*.59,Math.abs(lateral))
    const baseGrass=.70+.23*patch+.045*moisture
    const lushness=repeating?median*.12:shoulder*.10
    const vegetation=paint*(.22+.78*stockClearance)
    const grass=clamp(vegetation*(baseGrass+lushness)*(1-soil*.90)*(1-alley*.33))
    const heightBase=repeating
      ?.72+.22*patch+.31*median-soil*.88
      :.56+.18*patch+.52*shoulder-soil*.72
    const height=Math.max(0,heightBase)*heightMask*(.48+.52*stockClearance)*(1-alley*.08)
    const weedBase=.035+.11*patch+.23*edgeBand+(repeating?.17:.14)*middleDrift+.07*shoulder
    const weeds=clamp(vegetation*weedBase*(1-soil*.54)*(1-alley*.54))
    const weedHeight=Math.max(0,.42+.18*patch+.23*edgeBand+.11*middleDrift+.08*shoulder)*heightMask*(.48+.52*stockClearance)*(1-alley*.08)
    const pigment=clamp(.065*(patch-.5)+.035*median-soil*.145,-.24,.12)
    const tone=1+pigment
    const earthTone=(1.08-moisture*.34+(patch-.5)*.07)*(1-.32*stockSoil)
    const rutWear=clamp(wear*continuity*rut)
    return {x,z,laneIndex,laneCenterX,trackCenterX:laneCenterX,lateral,rutLateral,
      rutDistance,stockX,stockDistance,wear,moisture,paint,heightMask,patch,continuity,rut,core,
      gapBand,broad,rutSoil,stockSoil,soil,alleySoil,alley,laneParity,median,tone,earthTone,
      shoulder,edge:edgeBand,stock:stockClearance,grass,height,weeds,weedHeight,pigment,rutWear}
  }

  // Placement invokes these in sequence at the same root. Reuse that site's
  // field bundle so shared masks and climate bands are evaluated only once.
  let lastX=NaN,lastZ=NaN,lastField
  const at=(x,z)=>{
    if(x===lastX&&z===lastZ)return lastField
    lastField=fieldCpu(x,z)
    lastX=x;lastZ=z
    return lastField
  }
  // Density comes first at a new root and samples did not come from planting: both ask the masks again.
  const fresh=(x,z)=>{lastX=NaN;return at(x,z)}
  const grass={
    densityAt:(x,z)=>fresh(x,z).grass,
    heightScaleAt:(x,z)=>at(x,z).height,
    pigmentAt:(x,z,base)=>clamp(finite(base,'base pigment')+at(x,z).pigment)
  }
  const weeds={
    densityAt:(x,z)=>fresh(x,z).weeds,
    heightScaleAt:(x,z)=>at(x,z).weedHeight
  }

  function fieldNode(xz){
    const x=xz.x,z=xz.y
    const slow=sin(z.mul(.105).sub(phase*.91))
    const broad=sin(z.mul(.25).add(phase).add(slow.mul(.35)))
    const wander=broad.mul(wanderAmplitude*.67).add(slow.mul(wanderAmplitude*.33))
    const laneIndex=repeating?floor(x.sub(wander).div(rowSpacing).add(.5)):float(0)
    const laneCenter=laneIndex.mul(rowSpacing).add(wander)
    const lateral=x.sub(laneCenter)
    const signedRut=lateral.sub(lateral.lessThan(0).select(-gauge*.5,gauge*.5))
    const rutDistance=abs(signedRut)
    const middle=sin(z.mul(.78).add(lateral.mul(1.25)).sub(phase*.73))
    const fine=sin(z.mul(1.9).sub(lateral.mul(3.2)).add(phase*1.71))
    const gapHigh=sin(z.mul(1.9).add(phase*1.71)
      .add(sin(z.mul(.43).add(phase*.31)).mul(.30))
      .add(sin(z.mul(.83).sub(phase*.57)).mul(.17))
      .add(sin(lateral.mul(1.25)).mul(.36)))
    const gapBand=float(.5).add(gapHigh.mul(.39)).add(middle.mul(.11))
    const edgeWarp=middle.mul(.040).add(fine.mul(.022))
    const edgeDistance=max(0,rutDistance.add(edgeWarp))
    const patch=float(.5).add(broad.mul(.22)).add(middle.mul(.16)).add(fine.mul(.08)).clamp(0,1)
    const continuity=broad.mul(.09).add(.91).mul(smoothstep(.10,.28,gapBand))
      .mul(1.08+.10*moisture)
    const outer=width*.5+.10+moisture*.05
    const inner=width*.32
    const rut=float(1).sub(smoothstep(inner,outer,edgeDistance))
    const core=float(1).sub(smoothstep(inner*.5,inner*1.5,edgeDistance))
    const paintInput=paintMaskNode==null?float(1)
      :typeof paintMaskNode==='function'?paintMaskNode(xz)
        :paintMaskNode.isNode?paintMaskNode:float(paintMaskNode)
    const paint=(typeof paintInput==='number'?float(paintInput):paintInput).clamp(0,1)
    const medianEdge=Math.max(0,gauge*.5-outer)
    const median=repeating
      ?float(1).sub(smoothstep(Math.max(0,medianEdge-.06),medianEdge+.12,abs(lateral)))
      :float(1).sub(smoothstep(gauge*.12,gauge*.43,abs(lateral)))
    const stockX=repeating?floor(x.div(rowSpacing)).add(.5).mul(rowSpacing):null
    const stockDistance=repeating?abs(x.sub(stockX)):null
    const stockClearance=repeating?smoothstep(.07,.32,stockDistance):float(1)
    const laneParity=alternateAlleys?laneIndex.sub(floor(laneIndex.div(2)).mul(2)):float(0)
    const alley=alternateAlleys?laneParity.mul(stockClearance):float(0)
    const shoulder=smoothstep(gauge*.5+outer*.65,gauge*.5+outer+.55,abs(lateral))
    const edgeBand=smoothstep(inner*.5,outer*.60,edgeDistance)
      .mul(float(1).sub(smoothstep(outer*.75,outer+.34,edgeDistance)))
    const middleDrift=float(1).sub(smoothstep(.055,gauge*.59,abs(lateral)))
    const rutSoil=rut.mul(.62).add(core.mul(.38)).mul(continuity).mul(wear*(1.08+.10*moisture))
      .mul(paint).mul(stockClearance.mul(.76).add(.24)).clamp(0,1)
    const stockSoil=repeating?float(1).sub(smoothstep(.07,.32,stockDistance)).mul(paint):float(0)
    const baseSoil=max(rutSoil,stockSoil)
    const alleySoil=alley.mul(paint).mul(patch.sub(.5).mul(.22).add(worked)).mul(float(1).sub(baseSoil))
    const soil=baseSoil.add(alleySoil).clamp(0,1)
    const pigment=float(.065).mul(patch.sub(.5)).add(median.mul(.035)).sub(soil.mul(.145)).clamp(-.24,.12)
    const tone=float(1).add(pigment)
    const earthTone=float(1.08-moisture*.34).add(patch.sub(.5).mul(.07))
      .mul(float(1).sub(stockSoil.mul(.32)))
    return {soil,rutSoil,stockSoil,alleySoil,alley,pigment,tone,earthTone}
  }
  function groundColorNode(xz,grassColor,soilColor){
    const f=fieldNode(xz)
    // Keep the shared scalar fields in the vertex stage. Dense host terrain
    // meshes retain the broken rut edges without repeating trig per fragment.
    return mix(grassColor.mul(varying(f.tone)),soilColor.mul(varying(f.earthTone)),varying(f.soil))
  }

  return {
    seed,rowSpacing,gauge,width,wear,moisture,alleys,wanderAmplitude,
    sample(x,z){return {...fresh(x,z)}},
    grass,weeds,groundColorNode
  }
}
