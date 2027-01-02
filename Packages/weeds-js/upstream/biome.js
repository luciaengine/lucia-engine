import {Group,MathUtils} from 'three/webgpu'
import {texture} from 'three/tsl'
import {finite,positive,unit,pigment,groundDetail,releaseGroundDetail,centroid} from './foliage.js'
import {createGrass} from './grass.js'
import {createCrop,cropProfiles,createTallGrass,createWildflowers,createUnderstory,understoryProfiles,createWildPlant} from './crops.js'
import {arableProfiles,createMixedField} from './arable.js'
import {communityProfiles,createCommunity} from './community.js'
import {bedProfiles,getBedPlan} from './beds.js'
import {produceProfiles,wildPlantProfiles} from './species.js'
import {lagoonProfile,reefProfile,coralGardenProfile,lagoonField,plantLagoon} from './lagoon-plan.js'
import {createTrackProfile} from './tracks.js'

// Height denotes the nominal upper canopy. Coordinates are local meters.
// A project can supply its own moisture, disturbance and ground cover maps.
export const biomeProfiles=Object.freeze({
  ...communityProfiles,
  ...bedProfiles,
  lagoon:lagoonProfile,reef:reefProfile,coralGarden:coralGardenProfile,
  ...arableProfiles,
  meadow:Object.freeze({height:.93,moisture:.448,disturbance:.27,maturity:.37}),
  dry:Object.freeze({height:.78,moisture:.13,disturbance:.14,maturity:.74}),
  reeds:Object.freeze({height:1.88,moisture:.79,disturbance:.12,maturity:.58}),
  floodplain:Object.freeze({height:1.88,moisture:.53,disturbance:.28,maturity:.54}),
  thicket:Object.freeze({height:1.18,moisture:.58,disturbance:.24,maturity:.51}),
  garden:Object.freeze({height:1.90,moisture:.44,disturbance:.19,maturity:.48}),
  tracks:Object.freeze({height:.48,moisture:.39,disturbance:.82,maturity:.48})
})

const sat=x=>MathUtils.clamp(x,0,1)
const ramp=(a,b,x)=>MathUtils.smoothstep(x,a,b)

function createPlannedBiome(options){
  const water=biomeProfiles[options.biome].submerged?lagoonField(options):null
  const plan=water?plantLagoon(water):getBedPlan(options)
  const {biome,seed,length,rowSpacing,rows}=plan
  const profile=biomeProfiles[biome]
  const {height=profile.height,maturity=profile.maturity,heightAt,surfaceAt,
    windExposureAt,windDirection,quality,distance,receiveShadow,castShadow,
    growth,fruit,season,wetness,drought,underground=false}=options
  if(typeof underground!=='boolean'||underground&&!profile.cutaway){
    throw new RangeError('Set underground to true only for a root bed')
  }
  positive(height,'height')
  const group=new Group(),layers=new Map()
  group.name=biome==='coralGarden'?'Coral garden':biome==='reef'?'Reef garden':water?'Lagoon meadow':'Bed · '+biome
  const common={contacts:options.contacts,leafSeparation:options.leafSeparation,macroAt:options.macroAt,seed,maturity,heightAt,surfaceAt,windExposureAt,windDirection,
    quality,distance,receiveShadow,castShadow,translucency:options.translucency,growth,fruit,season,wetness,drought,underground}
  const sizes={}
  function dispose(){
    group.removeFromParent()
    for(const field of layers.values())field.dispose()
    layers.clear()
  }
  try{
    for(const [species,roots] of Object.entries(plan.roots)){
      if(!roots.length)continue
      const type=water?wildPlantProfiles[species]:produceProfiles[species]??cropProfiles[species]
      sizes[species]=type.height/profile.height
      const create=water?createWildPlant:createCrop
      const field=create({...common,species,roots,...(water&&options.standAt!=null?{standAt:options.standAt}:{}),height:height*sizes[species],
        underground:underground&&type.harvest==='lift'})
      layers.set(species,field)
      group.add(field.group)
    }
  }catch(error){
    dispose()
    throw error
  }
  return {
    group,plan,dispose,
    update(camera,time,wind,contact,debug){
      for(const field of layers.values())field.update(camera,time,wind,contact,debug)
    },
    setGrowth(stage){for(const field of layers.values())field.setGrowth(stage)},
    setHeight(meters){
      positive(meters,'height')
      for(const [species,field] of layers)field.setHeight(meters*sizes[species])
    },
    setConditions(change){for(const field of layers.values())field.setConditions(change)},
    setFruitAt(species,index,amount){
      const field=layers.get(species)
      if(!field)throw new RangeError('No such plant in this bed')
      field.setFruitAt(index,amount)
    },
    sample(x,z){
      if(water)return water.sample(x,z)
      const row=rows[Math.round(z/rowSpacing)+1]
      const section=row?.sections.find(s=>x>=s.start&&x<s.end)
      if(!section)return {species:null,cover:0}
      const {species,offset,count}=section
      const list=plan.roots[species]
      let cover=0
      for(let i=offset;i<offset+count;i++){
        const root=list[i]
        cover=Math.max(cover,1-ramp(.04,rowSpacing*.52,Math.hypot(x-root.x,z-root.z)))
      }
      return {species,cover}
    },
    groundColorNode(xz,soil=pigment(0x644634)){
      if(water)return pigment(0xe4cf9f).mul(xz.y.mul(18).add(xz.x.mul(4).sin()).cos().mul(.055).add(.94))
      const ridge=xz.y.mul(Math.PI*2/rowSpacing).cos().mul(.5).add(.5)
      const edge=xz.x.abs().sub(length*.5).max(xz.y.abs().sub(rowSpacing*1.35))
      const weight=edge.mul(-6).add(.5).saturate()
      return soil.mul(ridge.mul(-.17).sub(.17).mul(weight).add(1))
    }
  }
}

export function createBiome(options={}){
  const {biome='meadow',seed=713,moistureAt,disturbanceAt,densityAt,heightScaleAt}=options
  if(!Object.hasOwn(biomeProfiles,biome))throw new RangeError('Unknown biome')
  if(Object.hasOwn(arableProfiles,biome))return createMixedField(options)
  if(biomeProfiles[biome].submerged||Object.hasOwn(bedProfiles,biome))return createPlannedBiome(options)
  if(Object.hasOwn(communityProfiles,biome))return createCommunity(options)
  const profile=biomeProfiles[biome]
  const thicket=biome==='thicket',garden=biome==='garden',tracks=biome==='tracks'
  const border=thicket||garden
  const {
    moisture=profile.moisture,disturbance=profile.disturbance,density=1,
    height=profile.height,variation=1,flowers=1,maturity=profile.maturity,
    heightAt,windExposureAt,windDirection,receiveShadow,extent,quality,distance,
    wetness,drought,growth=1,edgeAt,width=2.8
  }=options
  for(const [name,fn] of Object.entries({moistureAt,disturbanceAt,densityAt,heightScaleAt,edgeAt})){
    if(fn!=null&&typeof fn!=='function')throw new TypeError(name+' must be a function')
  }
  finite(seed,'seed')
  positive(height,'height')
  positive(density,'density')
  unit(moisture,'moisture')
  unit(disturbance,'disturbance')
  if(finite(variation,'variation')<0||variation>2)throw new RangeError('variation must be in [0,2]')
  if(finite(flowers,'flowers')<0)throw new RangeError('flowers must be nonnegative')

  if(border)positive(width,'width')
  const track=tracks?createTrackProfile({seed,rowSpacing:options.rowSpacing,alleys:options.alleys,
    gauge:options.gauge,width:options.trackWidth,wear:disturbance,moisture}):null
  let groundMap
  const axis=border&&!edgeAt?2.8/width:1
  const p=seed*.127
  const gradient=biome==='floodplain'
  const common={contacts:options.contacts,heightAt,surfaceAt:options.surfaceAt,season:options.season,fruit:options.fruit,windExposureAt,windDirection,receiveShadow,extent,quality,distance,
    wetness,drought,growth,maturity,translucency:options.translucency,
    // In borders only the upper layers cast, which get the option on their own.
    castShadow:!border&&options.castShadow}
  // The placement callbacks for one accepted root run in sequence.
  // Cache just that site. No per-frame CPU sampling or world-sized maps.
  let lastX,lastZ
  const site={}
  function at(x,z){
    if(x===lastX&&z===lastZ)return site
    const lens=.5+.24*Math.sin(x*1.03+.63*z+p+.97*Math.sin(z*1.47-.53*x))
      +.17*Math.sin(z*1.94-x*.83-p)+.09*Math.sin(x*4.73+z*2.83)
    const broad=Math.sin((.54*x-.37*z)*axis+1.6*Math.sin(.31*z*axis+p)+p)
    const channel=gradient?.37*Math.tanh((x+.86*Math.sin(.71*z)+.71*Math.sin(1.09*x+.2*z))*.55):0
    const damp=moistureAt?unit(moistureAt(x,z),'moistureAt result'):
      sat(moisture+channel+.104*broad+.19*(lens-.5))
    const open=disturbanceAt?unit(disturbanceAt(x,z),'disturbanceAt result'):
      sat(disturbance+.31*(lens-.5)+.12*Math.cos(x*2.05-z*.89))
    const cover=densityAt?sat(finite(densityAt(x,z),'densityAt result')):1
    site.moisture=damp
    site.disturbance=open
    site.vigor=sat(.10+.78*damp+.14*(lens-.5))
    if(border){
      // A host can provide the signed distance from a bed edge. Without
      // one, broad interlocking patches take the place of a fixed border.
      const flank=edgeAt?finite(edgeAt(x,z),'edgeAt result')/width:
        .46+.35*broad+.31*(lens-.5)+.095*Math.cos((.77*z+.83*x)*axis+p*.86)
      const band=ramp(.0,.17,flank)*(1-ramp(.86,1,flank))
      const inner=ramp(.24,.68,flank+.26*(lens-.5))
      const shelter=ramp(.14,.81,.54+.39*broad+.32*(lens-.5))
      const room=1-.92*ramp(.28,.99,open)
      const pocket=ramp(.24,.64,lens+.25*(shelter-.5))
      const fill=cover*band*density*room
      const lush=ramp(.06,.59,damp)
      site.edge=flank*width
      site.height=.67+.37*lush+.24*(lens-.5)
      site.grass=cover*sat((.75+.22*lush)*(1-band*room*(.3+.47*inner))*density)
      site.flowers=cover*sat(density*flowers*(1-.82*inner)*band*(.018+.12*pocket**2))
      if(thicket){
        site.bramble=sat(fill*(.24+.87*inner)*(.38+.81*pocket)*(.47+.57*lush))
        site.nettle=sat(fill*(.91-.69*inner)*(.14+.97*(1-pocket))*ramp(.06,.55,damp))
      }else{
        const bloom=fill*flowers*(.55+.47*lush)
        site.hollyhock=sat(bloom*inner*(.13+.97*pocket))
        site.sage=sat(bloom*(1-.83*inner)*(.24+.87*(1-shelter)+.33*(1-pocket)))
        site.flowers=Math.max(site.sage,site.hollyhock)
      }
      lastX=x;lastZ=z
      return site
    }
    if(tracks){
      const lane=track.sample(x,z)
      site.lateral=lane.lateral
      site.height=lane.height*(.76+.41*damp+.18*(lens-.5))
      site.grass=cover*sat(lane.grass*density)
      site.flowers=cover*sat(lane.weeds*density*flowers*(.27+.34*lens))
      site.weedHeight=lane.weedHeight
      lastX=x;lastZ=z
      return site
    }
    const wet=ramp(.65,.85,damp+.133*(lens-.5))
    const lush=ramp(.07,.55,damp)
    const clear=ramp(.45,.97,open)
    const islands=ramp(.23,.77,lens+.08*broad)
    const annuals=(1-wet)*(.46+.54*lush)*(.7+.5*open)
    const belt=ramp(.19,.62,.47+.41*Math.sin(x*2.18+z*1.52+.87*Math.cos(1.17*z+p)))
    site.height=.64+.43*lush+.22*(lens-.5)
    site.grass=cover*sat((.86+.17*lush-.31*clear-.31*wet)*density)
    site.hay=cover*sat((.11+.77*islands)*(.95-.38*lush)*(1-.96*wet)*(1-.64*clear)*density)
    site.reeds=cover*sat(wet*(.23+.76*islands)*(1-.55*clear)*density)
    site.cattail=ramp(.69,.94,damp)*(.036+.35*belt**3)
    site.poppy=annuals*(.011+.68*islands**3*ramp(.19,.66,open))
    site.cornflower=annuals*(.012+.14*(1-islands)**2*belt)
    site.chamomile=annuals*(.016+.29*belt**2*(1-islands*.58))
    site.flowers=cover*sat((site.poppy+site.cornflower+site.chamomile)*flowers*density)
    lastX=x;lastZ=z
    return site
  }
  function scale(x,z){
    const value=heightScaleAt?finite(heightScaleAt(x,z),'heightScaleAt result'):1
    if(value<0)throw new RangeError('heightScaleAt must be nonnegative')
    return value
  }
  const vigorAt=(x,z,v)=>.67*at(x,z).vigor+.33*v
  const group=new Group(),layers=[]
  group.name='Biome · '+biome
  const add=(field,meters)=>{
    layers.push({field,meters})
    group.add(field.group)
    return field
  }
  const short=border||tracks
  const lowLane=tracks&&options.rowSpacing>0
  const turf=tracks?(lowLane?.22:.48):thicket?.385:garden?.246:.52
  // The short sward merges into the terrain before the upper canopy.
  // A larger sightline should not reserve hundreds of nearly empty tiles.
  const localRange=border||lowLane?(quality===0?10:14):tracks?(quality===0?16:22):(quality===0?13:18)
  const grassRange=distance>22?distance:Math.min(distance??22,localRange)
  const grassOptions=short?{
    width:tracks?.014:.016,
    root:0x233620,fresh:tracks?0x729e37:garden?0x639839:0x5e902f,dry:0xd9ad5e
  }:{root:0x203920,fresh:0x51983c,dry:0xd9ac55}
  const base=add(createGrass({...common,...grassOptions,seed,style:'meadow',distance:grassRange,
    density:tracks?.69:border?.58:.86,cutHeight:0,
    seedHeads:.015,heightVariation:.41*variation,clumping:.72,
    densityAt:(x,z)=>at(x,z).grass,
    heightScaleAt:(x,z)=>at(x,z).height*scale(x,z),
    pigmentAt:track?track.grass.pigmentAt:(x,z,v)=>v*.53+1.08*(1-at(x,z).vigor)-.349
  }),turf)
  if(border){
    let priority
    function understory(species,offset,mass){
      const height=understoryProfiles[species].height
      const taller=priority
      const field=add(createUnderstory({...common,species,castShadow:options.castShadow,seed:seed+offset,vigorAt,density:mass,
        heightVariation:.20*variation,densityAt:(x,z)=>at(x,z)[species],
        heightScaleAt(x,z){
          // This callback runs only after a candidate passed the density
          // mask. A missed probe is usually just one or two cell hashes.
          if(taller?.hasRootNear(x,z,thicket?.16:.185))return 0
          return (.61+.39*at(x,z).height)*scale(x,z)
        }
      }),height)
      priority=field
    }
    if(thicket){
      understory('bramble',11,1.50)
      understory('nettle',23,1.26)
    }else if(flowers>0){
      understory('hollyhock',47,1.17)
      understory('sage',71,1.38)
    }
  }
  if(!short)add(createTallGrass({...common,species:'hay',seed:seed+11,vigorAt,
    heightVariation:.29*variation,densityAt:(x,z)=>at(x,z).hay,
    heightScaleAt:(x,z)=>(.42+.47*at(x,z).height)*scale(x,z)
  }),.93)
  if(flowers>0&&!garden){
    const accents=tracks?{poppy:.009,cornflower:.067,chamomile:1}:{poppy:.04,cornflower:.29,chamomile:1}
    const mixAt=short?()=>accents:at
    const flowerHeight=tracks?(lowLane?.25:.52):thicket?.62:.73
    add(createWildflowers({...common,seed:seed+31,
      ...(short?{rowSpacing:.36,spacing:.26,distance:Math.min(distance??22,12)}:{}),
      heightVariation:.25*variation,densityAt:(x,z)=>at(x,z).flowers,mixAt,
      heightScaleAt:(x,z)=>(tracks?at(x,z).weedHeight:.71+.38*at(x,z).height)*scale(x,z)
    }),flowerHeight)
  }
  if(!short&&(moistureAt||gradient||moisture>.31))add(createTallGrass({...common,species:'reeds',
    seed:seed+79,vigorAt,heightVariation:.23*variation,
    densityAt:(x,z)=>at(x,z).reeds,cattailAt:(x,z)=>at(x,z).cattail,
    heightScaleAt:(x,z)=>(.56+.48*at(x,z).vigor)*scale(x,z)
  }),1.88)

  function setHeight(meters){
    const factor=positive(meters,'height')/profile.height
    for(const l of layers)l.field.setHeight(l.meters*factor)
  }
  setHeight(height)
  return {
    group,setHeight,
    groundColorNode(xz,soil){
      const turf=base.groundColorNode(xz)
      const ground=track?track.groundColorNode(xz,turf,soil??pigment(0x86603e)):turf
      groundMap??=groundDetail()
      const grain=texture(groundMap,centroid(xz.mul(.283))).r
      return ground.mul(grain.mul(.91).add(.53))
    },
    // Ask the masks again: a host may have changed them since the last call.
    sample(x,z){lastX=undefined;return {...at(x,z)}},
    update(camera,time,wind,contact,debug){
      for(const l of layers)l.field.update(camera,time,wind,contact,debug)
    },
    setGrowth(progress,cut=0){
      for(const l of layers)l.field.setGrowth(progress,cut)
    },
    setConditions(values){for(const l of layers)l.field.setConditions(values)},
    dispose(){
      group.removeFromParent()
      for(const l of layers)l.field.dispose()
      layers.length=0
      if(groundMap)releaseGroundDetail()
      groundMap=null
    }
  }
}
