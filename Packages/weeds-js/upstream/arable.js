import {Group} from 'three/webgpu'
import {mix,smoothstep} from 'three/tsl'
import {createCrop,cropProfiles,createWildflowers,createWindrows} from './crops.js'
import {createVineyard,vineyardProfile} from './vineyard.js'
import {positive,unit,finite,cellSeed} from './seed.js'

function field(label,height,rowSpacing,spacing,maturity,mix,cultivation,note){
  return Object.freeze({label,height,rowSpacing,spacing,maturity,moisture:.54,disturbance:.12,
    mix:Object.freeze(mix),cultivation:Object.freeze(cultivation),note})
}
export const arableProfiles=Object.freeze({
  palatinate:field('Palatinate summer',1.72,.754,.407,.54,{tobacco:1},
    {ripening:.51,gaps:.19},'Tobacco, a flowering boundary, wheat and a row of vines.'),
  medieval:field('Medieval cropland',1.31,.123,.109,.63,
    {spelt:46,rye:23,emmer:24,wildflowers:4,corncockle:3},
    {sowing:'broadcast',gaps:.46,ripening:.92,lodging:.28},'Spelt, rye and emmer share a broadcast seedbed with cornflowers and corncockles.'),
  albLentils:field('Swabian lentils',.846,.19,.105,.52,{lentil:71,oats:29},
    {gaps:.21,ripening:.59},'Oats stand above a carpet of lentils. Adjust the share of the support crop.'),
  cloverLey:field('Clover ley',.74,.169,.131,.49,{alfalfa:46,crimsonClover:30,sainfoin:12,oats:12},
    {sowing:'broadcast',gaps:.23,ripening:.49},'Alfalfa and crimson clover mingle with sainfoin and scattered oats.'),
  coverCrop:field('Flowering cover crop',.987,.181,.144,.51,{phacelia:52,mustard:31,oilRadish:17},
    {sowing:'broadcast',gaps:.26,ripening:.38},'Blue phacelia, white mustard and oil radish follow the summer harvest.'),
  aftermath:field('Harvest aftermath',.32,.176,.136,.92,{stubble:1},
    {gaps:.14,ripening:.27},'Loose straw covers short stubble in long, uneven windrows.'),
  fallow:field('Neglected field',1.04,.189,.144,.65,
    {rye:33,vetch:23,charlock:17,fullersTeasel:5,wildflowers:22},
    {sowing:'broadcast',gaps:.77,ripening:1,lodging:.86},'Pockets of rye survive between vetch, teasels, charlock and wildflowers.')
})

// Every crop visits exactly the same candidate lattice. A cell belongs to
// one species only. A thinner LOD cannot give its site to a neighbour.
export function createMixedField(options={}){
  const {biome='medieval',seed=713,quality=1,density=1,extent=18,
    heightAt,surfaceAt,windExposureAt,windDirection,receiveShadow,castShadow,
    densityAt,heightScaleAt,moistureAt,disturbanceAt,
    growth,season,wetness,drought,prefilter,variation=1,flowers=1}=options
  if(!Object.hasOwn(arableProfiles,biome))throw new RangeError('Unknown arable biome')
  const profile=arableProfiles[biome],custom=options.mix!=null
  const {height=profile.height,rowSpacing=profile.rowSpacing,spacing=profile.spacing,
    maturity=profile.maturity,moisture=profile.moisture,disturbance=profile.disturbance,
    cultivation=profile.cultivation,distance=22}=options
  finite(seed,'seed');positive(height,'height');positive(density,'density')
  positive(rowSpacing,'rowSpacing');positive(spacing,'spacing');positive(extent,'extent')
  unit(moisture,'moisture');unit(disturbance,'disturbance')
  if(finite(flowers,'flowers')<0)throw new RangeError('flowers must be nonnegative')
  for(const [key,fn] of Object.entries({densityAt,heightScaleAt,moistureAt,disturbanceAt})){
    if(fn!=null&&typeof fn!=='function')throw new TypeError(key+' must be a function')
  }
  const weights=options.mix??profile.mix
  if(!weights||typeof weights!=='object'||Array.isArray(weights))throw new TypeError('Expected crop weights')
  const species=[],thresholds=[]
  let total=0
  for(const [name,weight] of Object.entries(weights)){
    if(name!=='wildflowers'&&!Object.hasOwn(cropProfiles,name))throw new RangeError('Unknown mix species')
    if(finite(weight,'mix weight')<0)throw new RangeError('Negative mix weight')
    if(weight===0)continue
    const share=weight*(species.length?flowers:1)
    if(!share)continue
    species.push(name)
    total+=share
    thresholds.push(total)
  }
  positive(total,'total weight')
  const group=new Group(),layers=[]
  group.name='Field · '+(custom?'Mixed planting':profile.label)
  const pitch=spacing/density
  const valley=!custom&&biome==='palatinate',cut=!custom&&biome==='aftermath'
  const common={contacts:options.contacts,seed,quality,density,extent,heightAt,surfaceAt,windExposureAt,windDirection,
    receiveShadow,castShadow,translucency:options.translucency,growth,season,wetness,drought,prefilter,maturity,distance,
    heightVariation:.16*variation}
  const jitter=options.jitter??(cultivation?.sowing==='broadcast'||cultivation==='broadcast'?1:.63)
  const gap=Math.min(.052,Math.min(rowSpacing,pitch)*.52)
  const pick=(x,z)=>{
    if(species.length===1)return species[0]
    const bits=cellSeed(seed^0x643a19b,Math.floor(x/rowSpacing),Math.floor(z/pitch))
    const roll=(bits>>>0)/4294967296*total
    for(let i=0;i<species.length;i++)if(roll<thresholds[i])return species[i]
    return species.at(-1)
  }
  const at=(x,z)=>valley?x< -2.54?'vineyard':x<1.38?'tobacco':x<2.53&&flowers>0?'wildflowers':'wheat':pick(x,z)
  function cover(x,z){
    const mask=densityAt?unit(densityAt(x,z),'densityAt result'):1
    if(!mask)return 0
    const wear=disturbanceAt?unit(disturbanceAt(x,z),'disturbanceAt result'):disturbance
    return mask*(1-Math.max(0,wear-.12)/.88)
  }
  function scale(x,z){
    const humidity=moistureAt?unit(moistureAt(x,z),'moistureAt result'):moisture
    return (heightScaleAt?finite(heightScaleAt(x,z),'heightScaleAt result'):1)*(.73+.5*humidity)
  }
  function add(name,field,meters){
    layers.push({field,meters,name})
    group.add(field.group)
    return field
  }
  function setHeight(meters){
    const factor=positive(meters,'height')/profile.height
    for(const layer of layers)layer.field.setHeight(layer.meters*factor)
  }
  function dispose(){
    group.removeFromParent()
    for(const {field} of layers)field.dispose()
    layers.length=0
  }
  let primary,strip,grain,vines
  try{
    for(const name of species){
      const params={...common,species:name,rowSpacing,spacing,jitter,cultivation,clearance:gap,
        densityAt:(x,z)=>at(x,z)===name?cover(x,z):0,heightScaleAt:scale}
      const wild=name==='wildflowers'
      const metres=wild?.79:cropProfiles[name].height
      const factor=!custom&&name==='oats'?(biome==='cloverLey'?.71:.81):1
      const layer=add(name,wild?createWildflowers(params):createCrop(params),metres*factor)
      primary??=layer
    }
    if(valley){
      const part=name=>(x,z)=>at(x,z)===name?cover(x,z):0
      if(flowers>0)strip=add('wildflowers',createWildflowers({...common,heightScaleAt:scale,densityAt:part('wildflowers'),
        density:density*flowers,distance:Math.min(distance,14)}),.807)
      grain=add('wheat',createCrop({...common,species:'wheat',densityAt:part('wheat'),heightScaleAt:scale}),1.04)
      vines=add('vineyard',createVineyard({...common,densityAt:part('vineyard'),heightScaleAt:scale,
        distance:Math.min(distance,16),density:1}),vineyardProfile.height)
    }
    if(cut&&flowers>0){
      add('windrows',createWindrows({...common,heightScaleAt:scale,densityAt:cover,
        rowSpacing:5.21/Math.max(.5,flowers)}),.315)
    }
    setHeight(height)
  }catch(error){dispose();throw error}
  return {
    group,setHeight,dispose,pattern:primary.pattern,
    sample(x,z){
      // The pattern belongs to the first crop. The other strips of the valley are sown without it.
      const data=(!valley||at(x,z)==='tobacco')&&primary.pattern?.sample(x,z)||{density:1,height:1}
      const inside=Math.max(Math.abs(x),Math.abs(z))<=extent
      return {...data,species:inside?at(x,z):null,cover:inside?data.density*cover(x,z):0}
    },
    update(camera,time,wind,contact,debug){
      for(const {field} of layers)field.update(camera,time,wind,contact,debug)
    },
    setGrowth(stage){for(const {field} of layers)field.setGrowth(stage)},
    setConditions(change){for(const {field} of layers)field.setConditions(change)},
    groundColorNode(xz){
      const base=primary.groundColorNode(xz)
      if(!valley)return base
      const row=mix(vines.groundColorNode(xz),base,smoothstep(-2.87,-2.16,xz.x))
      if(!strip)return mix(row,grain.groundColorNode(xz),smoothstep(1.19,1.56,xz.x))
      const edge=mix(row,strip.groundColorNode(xz),smoothstep(1.19,1.56,xz.x))
      return mix(edge,grain.groundColorNode(xz),smoothstep(2.37,2.77,xz.x))
    }
  }
}
