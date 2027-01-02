import {plantTrees as grow} from './plant.js'

// Five grown trees of each species that look different from each other.
export const oakSeeds=[5,6,7,11,12],beechSeeds=[2,4,5,6,7],limeSeeds=[1,2,3,5,9],hornbeamSeeds=[1,3,4,5,6]

export const seedsOf={oak:oakSeeds,beech:beechSeeds,lime:limeSeeds,hornbeam:hornbeamSeeds}

// Keep worker buffers and mesh replacement internal. The public counters
// and distances track the live stand as the camera moves.
function canopyHandle(stand){
  const {group,update,warm,dispose,complete}=stand
  return {group,update,warm,dispose,...complete&&{complete},...stand.limbs&&{limbs:stand.limbs},
    get info(){return stand.info},
    get near(){return stand.near},
    get season(){return stand.season},
    set season(value){stand.season=value}}
}

/** Plant a mixed stand from exact species and seed values. */
export async function plantTrees(places,options){
  const stage=options?.stage
  if(stage?.onPreview)options={...options,stage:{...stage,onPreview:stand=>stage.onPreview(canopyHandle(stand))}}
  return canopyHandle(await grow(places,options))
}

/**
 * Plant oaks on a list of places: [{at:[x,y,z], seed, turn, scale, tall, tone, warm}].
 * Every whole number is a valid seed; it picks one of the five trees. Returns
 * {group, update(camera, seconds, wind, pixelsHigh), info, dispose()}.
 */
export const plantOaks=(places,options)=>pick('oak',oakSeeds,places,options)
/** Beeches: slender limbs, smooth grey bark, flat sprays of oval leaves. */
export const plantBeeches=(places,options)=>pick('beech',beechSeeds,places,options)
/** Hornbeams: fluted grey stems that fork low, dense round crowns. */
export const plantHornbeams=(places,options)=>pick('hornbeam',hornbeamSeeds,places,options)
/** Limes: tall, closed crowns of heart-shaped leaves. */
export const plantLimes=(places,options)=>pick('lime',limeSeeds,places,options)
const pick=(kind,seeds,places,options)=>plantTrees(places.map((p,i)=>{
  const seed=Math.floor(p.seed??i+1)
  return {...p,kind,seed:seeds[((seed-1)%5+5)%5]}
}),options)
