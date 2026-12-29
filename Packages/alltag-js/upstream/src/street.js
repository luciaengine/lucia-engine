import {builders} from './render.js'
import {emit as emitCore} from './street/core.js'
import {collectionOf} from './plan.js'
import collections from './generated/street.js'

// Core fixtures live in src/street/core.js. Collection kinds dispatch by slug
// to the generated static street emitters.
export function emitStreet(builder,plan){
  if(plan.family!=='street')throw new RangeError('Expected a street plan')
  const slug=collectionOf(plan.kind)
  if(!slug)return emitCore(builder,plan)
  const emit=Object.hasOwn(collections,slug)&&collections[slug].emit
  if(!emit)throw new RangeError('Unknown street object '+plan.kind)
  emit(builder,plan)
}

export const {buildObject,prepareObject}=builders(emitStreet)
export {planObject,describeObject} from './plan.js'
