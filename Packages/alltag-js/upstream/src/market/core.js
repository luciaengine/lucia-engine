import { emitStand } from './stand.js'
import { foldingTable, stool, fruitCrate } from './wood.js'
import { mug, basket, scale, handcart, milkCan } from './metal.js'
import { sack, gloves } from './softgoods.js'
import { collectionOf } from '../plan.js'

// Core market kinds only. src/market.js adds the collection kinds, so the lazy
// loader can build a core kind without any supplemental geometry.
export function emit(builder,plan) {
  if (plan.family!=='market') throw new RangeError('Expected a market plan')
  if (['chalkboard','marketStall','bottle'].includes(plan.kind)) return emitStand(builder,plan)
  const make=!collectionOf(plan.kind)&&{foldingTable,stool,mug,basket,fruitCrate,sack,scale,handcart,gloves,milkCan}[plan.kind]
  if (!make) throw new RangeError('Unknown market object '+plan.kind)
  return make(builder,plan)
}
