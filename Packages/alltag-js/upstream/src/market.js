import { builders } from './render.js'
import { emit as emitCore } from './market/core.js'
import { collectionOf } from './plan.js'
import collections from './generated/market.js'

export function emitMarket(builder,plan) {
  if (plan.family!=='market') throw new RangeError('Expected a market plan')
  // Core kinds live in src/market/core.js. Collection kinds dispatch by slug
  // to the generated static market emitters.
  const slug=collectionOf(plan.kind)
  if (!slug) return emitCore(builder,plan)
  const emit=Object.hasOwn(collections,slug)&&collections[slug].emit
  if (!emit) throw new RangeError('Unknown market object '+plan.kind)
  return emit(builder,plan)
}

export const {buildObject,prepareObject}=builders(emitMarket)
export { planObject, describeObject } from './plan.js'
