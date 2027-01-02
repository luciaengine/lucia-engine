import {Group,MathUtils} from 'three/webgpu'
import {texture} from 'three/tsl'
import {createTrackProfile} from './tracks.js'
import {random} from './seed.js'
import {inSeason,seasonName} from './seasons.js'
import {finite,positive,unit,pigment,centroid,groundDetail,releaseGroundDetail} from './foliage.js'
import {createGrass} from './grass.js'
import {createWildPlant,wildPlantProfiles} from './crops.js'
import {standDistance} from './distance.js'

function profile(height,moisture,disturbance,maturity,grass,species){
  return Object.freeze({height,moisture,disturbance,maturity,grass,species:Object.freeze(species)})
}

export const communityProfiles=Object.freeze({
  pond:profile(1.14,.68,.06,.5,.195,['whiteWaterLily','yellowPondLily','frogbit','pondweed',
    'waterCrowfoot','floweringRush','arrowhead','marshMarigold']),
  hayfield:profile(.98,.54,.11,.5,.255,['greatBurnet','brownKnapweed','oxeyeDaisy','redClover']),
  vineFloor:profile(.185,.48,.21,.45,.086,['grapeHyacinth']),
  windowBox:profile(.38,.47,.02,.51,0,['trailingPelargonium','uprightGeranium','nasturtium']),
  cottage:profile(1.1,.46,.084,.56,.091,['redCurrant','shrubRose','lavender','dahlia','calendula']),
  backwater:profile(1.25,.61,.09,.48,.182,['meadowsweet','purpleLoosestrife','sedge','duckweed']),
  springWood:profile(.82,.71,.12,.43,.09,['woodFern','wildGarlic','woodAnemone','fiddlehead']),
  winterEdge:profile(1.45,.31,.16,.9,.26,['teasel','thistle','dryStems']),
  pasture:profile(.125,.52,.19,.54,.064,['plantain','dandelion','whiteClover','daisy']),
  verge:profile(1.62,.35,.17,.48,.31,['mullein','chicory','wildCarrot','bugloss','yarrow']),
  primeval:profile(1.72,.68,.107,.44,.139,
    ['ostrichFern','royalFern','bracken','butterbur','giantHorsetail','hartsTongue']),
  woodland:profile(.82,.64,.19,.45,.185,['woodFern','yarrow']),
  wetland:profile(1.65,.57,.1,.49,.21,['cattail','yellowIris','rush','sedge'])
})

const sat=x=>MathUtils.clamp(x,0,1)
const ramp=(a,b,x)=>MathUtils.smoothstep(x,a,b)
const patch=(x,z,p)=>.5+.24*Math.sin(x*1.63+Math.sin(z*1.31+p)+p)
  +.18*Math.cos(z*2.15-x*.83-p)+.08*Math.sin(z*5.81+x*4.68+.46*p)

// Coordinates are local to the soil surface. Trailing stems grow towards
// +Z. One shared row keeps shallow root systems away from the back wall.
export function windowBoxLayout({width=1.65,seed=713}={}){
  positive(width,'width')
  const rng=random(finite(seed,'seed'))
  const n=Math.max(1,Math.round(width/.227))
  const roots={trailingPelargonium:[],uprightGeranium:[],nasturtium:[]}
  const accent=n>=5?Math.min(n-1,Math.floor(n*(.57+.32*rng()))):-1
  for(let i=0;i<n;i++){
    const species=i===accent?'nasturtium':i%2?'uprightGeranium':'trailingPelargonium'
    const x=width*((i+.46+.08*rng())/n-.5)
    const z=species==='uprightGeranium'?-.043:.033
    roots[species].push({x,z,scale:(.8+.18*rng())*Math.min(1,width/.22),
      yaw:(rng()-.5)*.49,variant:Math.floor(3*rng())})
  }
  return {width,depth:.19,roots}
}

// An edge is measured towards the plants. For a ditch, negative distances
// instead denote the water side. All masks are evaluated as tiles populate.
export function createCommunity(options){
  const {biome,seed=713,extent=18,quality=1,density=1,flowers=1,heightAt,heightScaleAt,
    windExposureAt,windDirection,receiveShadow,castShadow,densityAt,disturbanceAt,
    moistureAt,edgeAt,variation=1,wetness,drought,growth=1}=options
  const p=communityProfiles[biome]
  const {moisture=p.moisture,disturbance=p.disturbance,maturity=p.maturity,height=p.height}=options
  const low=biome==='pasture',water=biome==='wetland',wood=biome==='woodland'
  const hayfield=biome==='hayfield',spring=biome==='springWood',winter=biome==='winterEdge'
  const pond=biome==='pond',primeval=biome==='primeval'
  const bed=biome==='cottage',backwater=biome==='backwater',sill=biome==='windowBox'
  const {distance=low?9:17,width=sill?1.65:pond?4.2:water||backwater?2.54:2.23,cutHeight=low?.022:hayfield?.035:0,
    flowAt,depthAt,channelAt,waterLevel=0}=options
  finite(waterLevel,'waterLevel')
  let season=seasonName(options.season??(winter?'winter':'peak'))
  const lanes=biome==='vineFloor'?createTrackProfile({seed,rowSpacing:options.rowSpacing??2.25,
    alleys:options.alleys??'alternate',gauge:options.gauge,width:options.trackWidth,wear:disturbance,moisture}):null
  const box=sill?windowBoxLayout({width,seed}):null
  finite(seed,'seed');positive(height,'height');positive(density,'density');positive(width,'width')
  positive(distance,'distance');unit(moisture,'moisture');unit(disturbance,'disturbance')
  if(finite(variation,'variation')<0||variation>2)throw new RangeError('variation must be in [0,2]')
  if(finite(flowers,'flowers')<0)throw new RangeError('flowers must be nonnegative')
  for(const [key,fn] of Object.entries({heightAt,heightScaleAt,windExposureAt,densityAt,moistureAt,disturbanceAt,edgeAt,flowAt,depthAt,channelAt})){
    if(fn!=null&&typeof fn!=='function')throw new TypeError(key+' must be a function')
  }
  const group=new Group(),layers=[],s={},phase=seed*.4187
  group.name='Biome · '+biome
  let cx,cz,map,disposed=false
  function at(x,z){
    if(x===cx&&z===cz)return s
    const a=patch(x*.53,z*.53,phase),b=patch(x*1.56,z*1.56,phase+2.768)
    const c=patch(x*2.6,z*2.6,phase+1.57)
    const edge=edgeAt?finite(edgeAt(x,z),'edgeAt result'):water||backwater||pond?x+.56*Math.sin(1.3*z+phase):width*.5
    const u=edge/width
    const wet=moistureAt?unit(moistureAt(x,z),'moistureAt result'):
      sat(moisture+(a-.5)*.24+(water||backwater||pond?.34-ramp(-.36,.74,u)*.73:0))
    const wear=disturbanceAt?unit(disturbanceAt(x,z),'disturbanceAt result'):
      sat(disturbance+(c-.5)*.25+(edgeAt&&low?.78*(1-ramp(-.1,.42,edge)):0))
    const cover=(densityAt?sat(finite(densityAt(x,z),'densityAt result')):1)*density
    const mass=cover*(1-ramp(.7,1,wear))
    const vigor=sat(.26+wet*.52+.31*(b-.5)-.27*wear)
    s.moisture=wet;s.disturbance=wear;s.edge=edge;s.vigor=vigor
    s.scale=heightScaleAt?finite(heightScaleAt(x,z),'heightScaleAt result'):1
    if(s.scale<0)throw new RangeError('heightScaleAt must be nonnegative')
    if(box){
      s.grass=0;s.stature=1
      for(const name of p.species){
        s[name]=box.roots[name].some(root=>Math.hypot(root.x-x,root.z-z)<.075)?sat(mass*flowers):0
      }
    }else if(hayfield){
      const cover=mass*(edgeAt?ramp(-.04,.21,u):1)
      const lush=ramp(.34,.69,wet)
      const drifts=cover*flowers
      s.grass=sat(cover*(.8+.36*b))
      s.greatBurnet=sat(drifts*lush*(.012+.74*ramp(.36,.8,b)**2))
      s.brownKnapweed=sat(drifts*(.024+.43*ramp(.36,.78,1-c)**2)*(.48+.84*a))
      s.oxeyeDaisy=sat(drifts*(1-lush)*(.021+.72*ramp(.36,.8,1-a)**2))
      s.redClover=sat(drifts*(.044+.76*ramp(.25,.76,c)**2)*(.47+.51*wet))
      s.stature=.71+.44*vigor
    }else if(lanes){
      const lane=lanes.sample(x,z)
      const cover=mass*(1-ramp(.46,.79,wear))*(1-lane.alley)
      s.grass=sat(mass*lane.grass*(.86+.25*b))
      s.grapeHyacinth=sat(cover*flowers*(1-ramp(.13,.41,lane.rut))*
        ramp(.16,.33,lane.stockDistance)*(.018+.93*ramp(.34,.73,c)**2))
      s.soil=lane.soil;s.rut=lane.rut;s.alley=lane.alley
      s.stature=.91+.17*vigor
    }else if(bed){
      const margin=edgeAt?u:.5+.33*Math.sin(x*1.17+.38*Math.cos(z*.93))
      const inner=ramp(.46,.77,margin)
      const fill=mass*ramp(0,.075,margin)*(1-ramp(.91,1,margin))
      const border=fill*flowers
      const pocket=ramp(.29,.72,b)
      s.grass=sat(fill*(.13+.28*c))
      s.redCurrant=sat(fill*inner*(.07+.91*pocket))
      s.shrubRose=sat(border*inner*(.11+.95*(1-pocket)))
      s.lavender=sat(border*(1-ramp(.22,.46,margin))*(.8+.38*c))
      s.dahlia=sat(border*ramp(.22,.4,margin)*(1-inner)*(.09+.79*ramp(.37,.73,a)))
      s.calendula=sat(border*(1-inner)*ramp(.19,.35,margin)*(.23+.68*(1-c)))
      s.stature=.77+.37*vigor
    }else if(pond){
      const flow=flowAt?unit(flowAt(x,z),'flowAt result'):0
      const depth=depthAt?finite(depthAt(x,z),'depthAt result'):Math.max(0,-edge*.51)
      if(depth<0)throw new RangeError('depthAt must be nonnegative')
      const channel=channelAt?finite(channelAt(x,z),'channelAt result'):Infinity
      const still=mass*(1-ramp(.025,.23,flow))
      const margin=mass*(1-ramp(.58,1.05,edge))
      const pool=still*ramp(.45,.69,-edge)*(1-ramp(.76,1,-u))
      const shallows=margin*ramp(-.55,-.26,edge)*(1-ramp(.01,.19,edge))
      const cushion=pool*ramp(.19,.42,depth)*(1-ramp(1.43,2.1,depth))*
        ramp(.48,.66,channel)*(.22+.93*ramp(.24,.67,b))
      // Both large species share one jittered candidate lattice. A patch
      // chooses one of them before a smaller floater checks the clearance.
      const yellow=patch(x*.82,z*.82,phase+1.53)>.55
      s.whiteWaterLily=yellow?0:sat(cushion)
      s.yellowPondLily=yellow?sat(cushion):0
      const rafts=still*ramp(.19,.35,-edge)*ramp(.18,.28,channel)*ramp(.035,.21,depth)*
        (1-ramp(.81,1.24,depth))*(.035+.91*ramp(.36,.74,c))
      s.frogbit=sat(rafts*ramp(.38,.62,a)*(1-ramp(.37,.6,depth)))
      s.pondweed=sat(rafts*(1-ramp(.45,.61,a))*(.5+.54*b))
      s.waterCrowfoot=sat(rafts*ramp(.37,.56,depth)*ramp(.41,.69,a))
      s.arrowhead=sat(shallows*(1-ramp(.17,.34,depth))*(.39+.72*a)*ramp(.17,.28,channel))
      s.floweringRush=sat(shallows*flowers*(1-ramp(.11,.29,depth))*(.22+.78*(1-b))*ramp(.23,.36,channel))
      s.marshMarigold=sat(margin*flowers*ramp(-.014,.1,edge)*(.09+.79*ramp(.26,.64,b)))
      s.grass=sat(mass*ramp(.021,.34,edge)*(.73+.34*a))
      s.flow=flow;s.depth=depth;s.stature=.83+.27*vigor
    }else if(backwater){
      // No islands across a flowing channel. A strip of open water also
      // separates the leaves from the bank and hides shoreline clipping.
      const current=flowAt?unit(flowAt(x,z),'flowAt result'):0
      const channel=channelAt?finite(channelAt(x,z),'channelAt result'):Infinity
      const shore=mass*ramp(.018,.087,edge)*(1-ramp(.54,.91,u))
      const pool=mass*(1-ramp(-.26,-.17,edge))*ramp(-.83,-.44,u)*(1-ramp(.02,.23,current))
      s.grass=sat(mass*ramp(-.046,.18,edge)*(.71+.36*a))
      s.meadowsweet=sat(shore*flowers*(.032+.83*ramp(.3,.72,b)**2)*ramp(.19,.69,wet))
      s.purpleLoosestrife=sat(shore*flowers*(.049+.84*ramp(.35,.76,1-b)**2)*ramp(.23,.58,wet))
      s.sedge=sat(shore*(.16+.75*a)*(1-.57*s.meadowsweet)+mass*ramp(-.063,.01,edge)*(1-ramp(.02,.2,edge))*.73)
      s.duckweed=sat(pool*ramp(.43,.69,c)**1.5*(.43+.75*b)*ramp(.247,.34,channel))
      s.flow=current;s.stature=.68+.48*vigor
    }else if(spring){
      const hollow=mass*ramp(.32,.68,wet)
      const tuft=ramp(.26,.65,b)
      s.woodFern=sat(hollow*(.04+.72*ramp(.54,.81,a)**2))
      s.wildGarlic=sat(hollow*flowers*(.061+1.23*tuft**2)*(.6+.65*c))
      s.woodAnemone=sat(hollow*flowers*(.031+.88*(1-tuft)**2)*(.64+.46*a))
      s.fiddlehead=sat(hollow*(.013+.31*ramp(.55,.79,c)**2))
      s.grass=sat(mass*(.27+.33*a))
      s.stature=.75+.41*vigor
    }else if(winter){
      const fringe=mass*(edgeAt?ramp(.02,.16,u)*(1-ramp(.77,1,u)):1)
      const standing=ramp(.19,.72,b)
      s.teasel=sat(fringe*(.023+.61*ramp(.46,.78,a)**2))
      s.thistle=sat(fringe*(.019+.67*ramp(.38,.72,1-c)**2))
      s.dryStems=sat(fringe*(.16+.97*standing*standing))
      s.grass=sat(mass*(.36+.44*c));s.stature=.49+.47*standing+.31*vigor
    }else if(low){
      const margin=edgeAt?ramp(-.055,.046,edge):1
      const turf=mass*margin
      s.grass=sat(turf*(1-.69*wear)*(.94+.31*a))
      s.plantain=sat(turf*(.07+.45*wear)*(.16+1.32*c))
      s.dandelion=sat(turf*flowers*(.087+.52*ramp(.45,.84,b))*(.36+.82*a))
      s.whiteClover=sat(turf*flowers*(.074+.95*ramp(.30,.75,a)**2)*(.47+.79*c)*(.53+wet))
      s.daisy=sat(turf*flowers*(.052+.56*ramp(.38,.82,1-b)**2)*(.56+.76*c))
      s.stature=.71+.33*vigor-.22*wear
    }else if(water){
      const bank=mass*ramp(-.36,-.17,u)*(1-ramp(.72,1.22,u))
      s.grass=sat(cover*(1-ramp(.54,.79,wet))*ramp(-.02,.16,u))
      s.cattail=sat(bank*ramp(.64,.83,wet)*(.16+1.15*ramp(.27,.73,a)))
      s.yellowIris=sat(bank*flowers*ramp(.51,.68,wet)*(1-ramp(.78,.93,wet))*(.05+.71*ramp(.44,.77,b)))
      s.rush=sat(bank*ramp(.45,.72,wet)*(.1+.96*(1-a))*(1-.55*s.cattail))
      s.sedge=sat(bank*ramp(.23,.51,wet)*(1-ramp(.66,.8,wet))*(.38+.99*c))
      s.stature=.62+.52*vigor
    }else if(primeval){
      // A signed distance in metres keeps the centre of a route open.
      // Wide fronds start further in than the shorter plants at the lip.
      const verge=mass*(edgeAt?ramp(.012,.39,edge):1)
      const grove=verge*(edgeAt?ramp(.29,1.08,edge):1)
      const moist=ramp(.31,.67,wet),seep=ramp(.57,.86,wet)
      const hollow=ramp(.26,.68,a),bank=ramp(.36,.72,b)
      const sheltered=grove*(1-.64*wear)
      s.ostrichFern=sat(sheltered*moist*(.067+.61*hollow)*(.93-.55*bank))
      s.royalFern=sat(sheltered*seep*(.091+.56*bank)*(.52+.74*hollow))
      s.bracken=sat(grove*(1-ramp(.55,.82,wet))*(.21+.57*(1-hollow))*(.66+.48*c))
      s.butterbur=sat(sheltered*moist*(.048+.74*seep)*(.98-.62*hollow))
      s.giantHorsetail=sat(verge*seep*(.051+.49*bank**2)*(.66+.54*c))
      s.hartsTongue=sat(verge*moist*(.14+.59*ramp(.36,.73,c))*(1-.48*wear))
      s.grass=sat(verge*(.29+.48*b)*(1-.55*s.ostrichFern-.32*s.butterbur))
      s.stature=.51+.73*vigor+.12*(c-.5)
      // Only a few well-watered crowns overtop the surrounding stand.
      s.crownScale=1+.64*moist*ramp(.672,.859,.57*a+.43*c)
    }else if(wood){
      const edgeMix=edgeAt?ramp(-.10,.28,u):1
      const grove=mass*edgeMix*ramp(.27,.58,wet)
      s.woodFern=sat(grove*(.13+1.23*ramp(.20,.68,a))*(.59+.69*b))
      s.yarrow=sat(mass*flowers*(1-s.woodFern)*(.02+.14*b*b))
      s.grass=sat(cover*(.8-.67*s.woodFern)*(.71+.46*b))
      s.stature=.55+.65*vigor
    }else{
      const strip=edgeAt?ramp(-.03,.12,u)*(1-ramp(.88,1.05,u)):1
      const field=mass*flowers*strip*(.51+.7*a)
      const dry=1-ramp(.28,.65,wet)
      s.grass=sat(cover*(.57+.41*c)*(.6+.31*strip))
      s.mullein=sat(field*(.013+.31*ramp(.54,.79,b)**2)*(.43+.74*dry))
      s.chicory=sat(field*(.028+.32*ramp(.44,.77,1-c)**2))
      s.wildCarrot=sat(field*(.05+.36*ramp(.4,.8,a)**2)*(.45+.64*b))
      s.bugloss=sat(field*(.012+.43*ramp(.57,.84,c)**2)*(.31+.86*dry))
      s.yarrow=sat(field*(.044+.45*ramp(.36,.86,1-b)**2))
      s.stature=.58+.69*vigor
    }
    cx=x;cz=z
    return s
  }
  const common={contacts:options.contacts,heightAt,surfaceAt:options.surfaceAt,season,fruit:options.fruit,windExposureAt,windDirection,extent,quality,receiveShadow,wetness,drought,maturity,growth,cutHeight,
    translucency:options.translucency}
  function add(field,meters){
    group.add(field.group)
    layers.push({field,meters})
    return field
  }
  const protectedRoots=[]
  const short=low||!!lanes||spring||bed||primeval
  const turf=sill?null:add(createGrass({...common,heightAt:pond&&!heightAt?()=>waterLevel:heightAt,shortRange:short,style:short?'lawn':'meadow',height:p.grass,
    width:short?.0067:.0145,seed,root:wood||spring||primeval?0x183322:low?0x1a4423:0x263e16,
    fresh:wood||spring||primeval?0x60863c:water||backwater?0x72933b:low?0x649a38:0x86a942,dry:low?0xb7bd50:0xd9b34d,
    density:low?1.83:primeval?.47:.72,distance:Math.min(distance,short?6.6:15),
    seedHeads:low||primeval?0:.035,heightVariation:.33*variation,clumping:low?.36:.71,
    patchSize:low?1.14:2.8,clumpSize:low?.19:.45,densityAt:(x,z)=>at(x,z).grass,
    heightScaleAt(x,z){
      const size=at(x,z).scale*s.stature
      if(low){
        // Leave sunlight at the centres of broad rosettes even after mowing.
        for(const root of protectedRoots)if(root.hasRootNear(x,z,.054))return size*(.205+.113*Math.sin(x*193+z*79)**2)
      }
      return size
    },
    pigmentAt:(x,z,v)=>low?.23*v+.35*(1-at(x,z).vigor)-.126:.43*v+.63*(1-at(x,z).vigor)-.11
  }),p.grass)
  // Large crowns have priority. Small pasture plants check the two
  // broad rosettes at planting time. Shrubs and pads also reserve space.
  let dominant,rose,firstLily,secondLily
  for(const [i,species] of p.species.entries()){
    if(!flowers&&wildPlantProfiles[species].blooms)continue
    const descriptor=wildPlantProfiles[species]
    const obstacle=pond||primeval||descriptor.floating?null:dominant
    // Capture only the earlier, larger crowns. Siblings at the bottom of
    // the canopy can coexist. No collision checks run on moving leaves.
    const crowns=primeval?protectedRoots.slice():null
    const lily=pond&&descriptor.lily
    const floating=pond&&descriptor.floating&&!lily
    const second=bed?rose:null
    const fixed=box?.roots[species].filter(({x,z})=>at(x,z)[species]>0&&s.scale>0)
      .map(root=>({...root,scale:root.scale*at(root.x,root.z).scale}))
    const standAt=options.standAt??(pond||hayfield||backwater||winter||spring||bed||lanes||primeval?
      standDistance(descriptor,quality):false)
    const otherCrown=low&&i>1?protectedRoots[1]:null
    const rooted=pond&&!descriptor.floating&&!heightAt&&!options.surfaceAt
    const field=add(createWildPlant({...common,species,castShadow,seed:seed+23+113*(lily?0:i),
      roots:fixed,standAt,
      surfaceAt:descriptor.floating?undefined:options.surfaceAt,
      heightAt:descriptor.floating?()=>waterLevel:rooted?(x,z)=>waterLevel-at(x,z).depth:heightAt,
      distance:low?Math.min(distance,7.4):distance,heightVariation:(lily?.069:low?.105:.185)*variation,
      densityAt:(x,z)=>at(x,z)[species],vigorAt:(x,z,v)=>.65*at(x,z).vigor+.35*v,
      heightScaleAt(x,z){
        if(crowns)for(const crown of crowns){
          const tallRush=species==='giantHorsetail'&&crown.name==='butterbur'
          const gap=(descriptor.clearance+crown.width)*(tallRush?.971:i<4?.55:.32)
          if(crown.field.hasRootNear(x,z,gap))return 0
        }
        if(floating&&(firstLily?.hasRootNear(x,z,.528)||secondLily?.hasRootNear(x,z,.528)))return 0
        if(obstacle?.hasRootNear(x,z,low?(i===1?.094:.063):bed?.48:wood||spring?.19:water||backwater?.091:hayfield?.083:.132))return 0
        if(second?.hasRootNear(x,z,.34))return 0
        if(otherCrown?.hasRootNear(x,z,.066))return 0
        const scale=at(x,z).scale
        return scale*(primeval&&i<4?s.stature*s.crownScale:low?.87+.19*s.vigor:s.stature)
      }
    }),descriptor.height)
    if(primeval&&i<4)protectedRoots.push({field,name:species,width:descriptor.clearance})
    if(low&&(species==='plantain'||species==='dandelion'))protectedRoots.push(field)
    if(species==='whiteWaterLily')firstLily=field
    if(species==='yellowPondLily')secondLily=field
    if(species==='shrubRose')rose=field
    dominant??=field
  }
  function setHeight(meters){
    const scale=positive(meters,'height')/p.height
    for(const l of layers)l.field.setHeight(scale*l.meters)
  }
  setHeight(height)
  return {group,setHeight,
    sample(x,z){
      const site={...at(finite(x,'x'),finite(z,'z'))}
      for(const name of p.species)if(!inSeason(wildPlantProfiles[name],season))site[name]=0
      return site
    },
    groundColorNode(xz){
      if(sill)return pigment(0x443020)
      map??=groundDetail()
      const salt=texture(map,centroid(xz.mul(low?1.91:.37))).r
      const value=low?salt.mul(1.34).add(.085):salt.mul(.88).add(.56)
      return turf.groundColorNode(xz).mul(value)
    },
    update(camera,time,wind,contact,debug){
      for(const l of layers)l.field.update(camera,time,wind,contact,debug)
    },
    setGrowth(progress,cut){for(const l of layers)l.field.setGrowth(progress,cut)},
    setConditions(change){
      for(const l of layers)l.field.setConditions(change)
      if(change?.season!==undefined)season=change.season
    },
    dispose(){
      if(disposed)return
      disposed=true
      group.removeFromParent()
      for(const l of layers)l.field.dispose()
      layers.length=0
      if(map)releaseGroundDetail()
      map=null
    }
  }
}
